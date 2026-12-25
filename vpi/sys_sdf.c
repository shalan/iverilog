/*
 * Copyright (c) 2007-2026 Stephen Williams (steve@icarus.com)
 *
 *    This source code is free software; you can redistribute it
 *    and/or modify it in source code form under the terms of the GNU
 *    General Public License as published by the Free Software
 *    Foundation; either version 2 of the License, or (at your option)
 *    any later version.
 *
 *    This program is distributed in the hope that it will be useful,
 *    but WITHOUT ANY WARRANTY; without even the implied warranty of
 *    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *    GNU General Public License for more details.
 *
 *    You should have received a copy of the GNU General Public License
 *    along with this program; if not, write to the Free Software
 *    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.
 */

# include  "sys_priv.h"
# include  "sdf_priv.h"
# include  <ctype.h>
# include  <limits.h>
# include  <math.h>
# include  <stdlib.h>
# include  <string.h>
# include  <assert.h>
# include  "ivl_alloc.h"

/*
 * These are static context
 */

int sdf_flag_warning = 0;
int sdf_flag_inform = 0;
static int sdf_flag_summary = 0;
int sdf_min_typ_max;

  /* Scope of the $sdf_annotate call. Annotation starts here. */
static vpiHandle sdf_scope;
static vpiHandle sdf_callh = 0;
  /* What one $sdf_annotate has set, for -sdf-summary. */
static struct {
      unsigned long cells, paths, checks, wires;
} sdf_total;
  /* The cell in process. */
static vpiHandle sdf_cur_cell;
static vpiHandle*wildcard_cells;
static size_t wildcard_count, wildcard_capacity;
static enum {
      SDF_NO_INSTANCE,
      SDF_SINGLE_INSTANCE,
      SDF_WILDCARD_INSTANCE
} instance_kind;
/* New timing checks require the selected instance to match the SDF CELLTYPE. Keep
   existing annotation kinds' historical mismatch behavior unchanged. */
static int sdf_cur_cell_type_matches;

static void collect_wildcard_cells(vpiHandle scope, const char*celltype)
{
      int type = vpi_get(vpiType, scope);
      if (type == vpiModule && !strcmp(celltype, vpi_get_str(vpiDefName, scope))) {
            if (wildcard_count == wildcard_capacity) {
                  wildcard_capacity = wildcard_capacity ? 2 * wildcard_capacity : 8;
                  wildcard_cells = realloc(wildcard_cells, wildcard_capacity * sizeof *wildcard_cells);
            }
            wildcard_cells[wildcard_count++] = scope;
      }
      vpiHandle scopes = vpi_iterate(vpiInternalScope, scope);
      if (!scopes) return;
      vpiHandle child;
      while ((child = vpi_scan(scopes))) {
            int child_type = vpi_get(vpiType, child);
            if (child_type == vpiModule || child_type == vpiGenScope)
                  collect_wildcard_cells(child, celltype);
      }
}

/* A malformed INSTANCE has no targets. A legal empty INSTANCE selects
   the annotation scope. A wildcard selects all matching definitions. */
static bool select_record_target(size_t index)
{
      if (instance_kind == SDF_NO_INSTANCE) return false;
      if (instance_kind == SDF_SINGLE_INSTANCE) return index == 0;
      if (index >= wildcard_count) return false;
      sdf_cur_cell = wildcard_cells[index];
      return true;
}

/* Timescale from the SDF file header, in seconds. IEEE 1497 makes 1ns the
   default when the header carries no (TIMESCALE ...) entry. */
double sdf_timescale = 1.0e-9;

/* SDF delay values are expressed in the SDF file's own timescale, but
   vpi_put_delays() with vpiScaledRealTime interprets them in the time units
   of the module that contains the annotated object, so convert between the
   two. IOPATH uses the CELL being processed; INTERCONNECT uses the module
   containing its destination port. Neither need have the same `timescale
   as the scope passed to $sdf_annotate. */
static double sdf_delay_scale(vpiHandle scope)
{
      if (scope == 0) scope = sdf_scope;
      int unit = vpi_get(vpiTimeUnit, scope);
      return sdf_timescale / pow(10.0, (double)unit);
}

/* Round a delay in module units to the local precision, then scale it
   to simulation ticks. A null result only checks the range. */
static bool sdf_effective_delay_ticks(double value, vpiHandle scope, s_vpi_time *result)
{
      if (!isfinite(value)) return false;
      if (value < 0.0) value = 0.0;
      int precision = vpi_get(vpiTimePrecision, scope);
      int shift = vpi_get(vpiTimeUnit, scope) - precision;
      double rounded = value * pow(10.0, shift) + 0.5;
      if (!isfinite(rounded) || rounded >= 18446744073709551616.0)
            return false;
      PLI_UINT64 ticks = (PLI_UINT64)rounded;
      shift = precision - vpi_get(vpiTimePrecision, 0);
      for (int idx = 0; idx < shift; idx += 1) {
            if (ticks > (~(PLI_UINT64)0) / 10) return false;
            ticks *= 10;
      }
      if (result) {
            result->type = vpiSimTime;
            result->high = ticks >> 32;
            result->low = (PLI_UINT32)ticks;
      }
      return true;
}
static char* sdf_fname = NULL;

static bool path_terminal_matches(struct sdf_path_port port, vpiHandle expr)
{
      if (!expr) return false;
      int type = vpi_get(vpiType, expr);
      bool is_bit = type == vpiNetBit || type == vpiRegBit;
      if (port.selected != is_bit) return false;
      if (is_bit) {
            if (vpi_get(vpiIndex, expr) != port.index) return false;
            expr = vpi_handle(vpiParent, expr);
      }
      const char*name = expr ? vpi_get_str(vpiName, expr) : 0;
      return name && strcmp(port.name, name) == 0;
}

/* Add the declared bit to diagnostics only for indexed terminals. */
static const char* path_index_suffix(struct sdf_path_port port, char buf[32])
{
      buf[0] = 0;
      if (port.selected) snprintf(buf, 32, "[%d]", port.index);
      return buf;
}

/* Only module paths have pulse limits that an SDF file can set. */
static void sdf_warn_pulse_limits(const struct sdf_delval_list_s*list,
                                  const int sdf_lineno)
{
      for (int idx = 0; idx < list->count && idx < 12; idx += 1) {
	    if (!list->reject[idx].defined && !list->error[idx].defined) continue;
	    vpi_printf("SDF WARNING: %s:%d: Pulse rejection limits ignored\n",
	               sdf_fname, sdf_lineno);
	    return;
      }
}

/* 0X, X1, 1X, X0, XZ, ZX from the six non-X transitions. */
static const unsigned x_left[6] = {0, 0, 1, 1, 2, 3};
static const unsigned x_right[6] = {2, 3, 4, 5, 4, 5};
static const bool x_use_max[6] = {false, true, false, true, true, false};

/* Expand a delay list to the twelve transitions. Increments must be expanded
 * before they are added: min(old_a + inc_a, old_b + inc_b) is not
 * old_x + min(inc_a, inc_b).
 * A derived value needs both operands; a null operand supplies no data,
 * so leave that transition unchanged rather than treating null as zero.
 */
static void expand_transitions(const struct sdf_delval_list_s*in,
                               struct sdf_delval_list_s*out)
{
      static const unsigned map1[6] = {0, 0, 0, 0, 0, 0};
      static const unsigned map2[6] = {0, 1, 0, 0, 1, 1};
      static const unsigned map3[6] = {0, 1, 2, 0, 2, 1};
      static const unsigned map6[6] = {0, 1, 2, 3, 4, 5};
      const unsigned*map = 0;

      switch (in->count) {
          case 1: map = map1; break;
          case 2: map = map2; break;
          case 3: map = map3; break;
          case 6: map = map6; break;
          case 12: *out = *in; return;
          default: assert(0); return;
      }
      out->count = 12;
      for (unsigned idx = 0; idx < 6; idx += 1)
            out->val[idx] = in->val[map[idx]];
      for (unsigned idx = 0; idx < 6; idx += 1) {
            struct sdf_delay_s a = out->val[x_left[idx]];
            struct sdf_delay_s b = out->val[x_right[idx]];
            struct sdf_delay_s*value = &out->val[6 + idx];
            value->defined = a.defined && b.defined;
            value->value = 0.0;
            if (value->defined)
                  value->value = x_use_max[idx] ? fmax(a.value, b.value)
                                             : fmin(a.value, b.value);
      }
}

/* Entries that were read and skipped because their construct is not
   supported. They are listed with -sdf-warn and always counted. */
static unsigned sdf_unsupported_count;

static const char* sdf_selected_value_name(void)
{
      return sdf_min_typ_max == _vpiDelaySelMinimum ? "min"
           : sdf_min_typ_max == _vpiDelaySelMaximum ? "max" : "typ";
}

void sdf_unsupported(const char*what, const int sdf_lineno)
{
      sdf_unsupported_count += 1;
      if (sdf_flag_warning)
	    vpi_printf("SDF WARNING: %s:%d: %s is not supported; entry ignored.\n",
	               sdf_fname, sdf_lineno, what);
}

/* Values written as (min:typ:max) without the number that -Tmin, -Ttyp or
   -Tmax selects. They annotate nothing, which for a file that leaves out
   every typical number means the whole file. */
static unsigned sdf_missing_value_count;

void sdf_missing_value(const int sdf_lineno)
{
      sdf_missing_value_count += 1;
      if (sdf_flag_warning)
	    vpi_printf("SDF WARNING: %s:%d: value has no %s number; not annotated.\n",
	               sdf_fname, sdf_lineno, sdf_selected_value_name());
}

/* The unconditional absolute IOPATH entries of the cell entry being read,
   each with a mask of the transitions it annotates.
   A second entry for the same pins replaces the first on every path
   between them, which is seldom what the file means: OpenSTA writes one
   entry per timing arc, and without sdf_cond in the liberty the two arcs
   of an XOR come out as two plain IOPATH entries. Such entries are listed
   with -sdf-warn and always counted. */
struct sdf_cell_iopath_s {
      char*name;
      unsigned mask;
};
static struct sdf_cell_iopath_s*sdf_cell_iopaths;
static size_t sdf_cell_iopath_count, sdf_cell_iopath_capacity;
static unsigned sdf_repeated_iopath_count;

static void sdf_cell_iopaths_clear(void)
{
      for (size_t idx = 0; idx < sdf_cell_iopath_count; idx += 1)
	    free(sdf_cell_iopaths[idx].name);
      sdf_cell_iopath_count = 0;
}

static void sdf_note_iopath(struct sdf_path_port src, struct sdf_path_port dst,
                            const struct sdf_delval_list_s*list,
                            const int sdf_lineno)
{
      struct sdf_delval_list_s all;
      unsigned mask = 0;
      expand_transitions(list, &all);
      for (int idx = 0; idx < 12; idx += 1)
	    if (all.val[idx].defined) mask |= 1U << idx;
      char src_bit[32], dst_bit[32];
      path_index_suffix(src, src_bit);
      path_index_suffix(dst, dst_bit);
      size_t len = strlen(src.name) + strlen(dst.name) + 80;
      char*name = malloc(len);
      snprintf(name, len, "%d %s%s %s%s", src.edge, src.name, src_bit,
               dst.name, dst_bit);
      for (size_t idx = 0; idx < sdf_cell_iopath_count; idx += 1) {
	    if (strcmp(sdf_cell_iopaths[idx].name, name) != 0) continue;
	    free(name);
	      /* Entries that give different transitions add up. */
	    const bool repeats = sdf_cell_iopaths[idx].mask & mask;
	    sdf_cell_iopaths[idx].mask |= mask;
	    if (!repeats) return;
	    sdf_repeated_iopath_count += 1;
	    if (sdf_flag_warning)
		  vpi_printf("SDF WARNING: %s:%d: IOPATH %s%s -> %s%s is given again "
		             "for the same cell; this entry replaces the earlier "
		             "one on every path between the two pins.\n",
		             sdf_fname, sdf_lineno, src.name, src_bit,
		             dst.name, dst_bit);
	    return;
      }
      if (sdf_cell_iopath_count == sdf_cell_iopath_capacity) {
	    sdf_cell_iopath_capacity = sdf_cell_iopath_capacity
	                             ? 2 * sdf_cell_iopath_capacity : 16;
	    sdf_cell_iopaths = realloc(sdf_cell_iopaths,
	                               sdf_cell_iopath_capacity
	                               * sizeof *sdf_cell_iopaths);
      }
      sdf_cell_iopaths[sdf_cell_iopath_count].name = name;
      sdf_cell_iopaths[sdf_cell_iopath_count++].mask = mask;
}

/* A delay list has one value, or one per transition for 2, 3, 6 or 12
   transitions. The parser fills up lists that leave out the last values of
   6 or 12, so only a list with too many is left to refuse here. */
static bool sdf_delval_count_ok(const struct sdf_delval_list_s*list,
                                const char*what, const int sdf_lineno)
{
      switch (list->count) {
	  case 1: case 2: case 3: case 6: case 12:
	    return true;
      }
      vpi_printf("SDF ERROR: %s:%d: %s has %d delay values; it can have 12 "
                 "at most. Entry skipped.\n", sdf_fname, sdf_lineno, what,
                 list->count);
      return false;
}

/* Hierarchy separators have been normalized to dots by the parser. Split
   before decoding escapes so a literal dot remains part of its local name.
   The lexer guarantees that a backslash is followed by a character. */
static char* next_component(char**cursor)
{
      char*name = *cursor;
      char*src = name;
      char*dst = name;
      while (*src && *src != '.') {
	    if (*src == '\\') src += 1;
	    *dst++ = *src++;
      }
      *cursor = *src ? src + 1 : 0;
      *dst = 0;
      return name;
}

/* The child scopes of every scope that INSTANCE names have led through, as an
   open hash table by parent and name. A flat gate level netlist has all its
   cells in one scope, and searching that scope once per CELL entry would take
   longer than anything else that the annotation does. An entry without a name
   marks a parent whose children are in the table. */
struct sdf_child_s {
      vpiHandle parent;
      char*name;
      vpiHandle child;
};
static struct sdf_child_s*sdf_children;
static size_t sdf_child_count, sdf_child_capacity;

static struct sdf_child_s* sdf_find_child(vpiHandle parent, const char*name)
{
      size_t idx = (size_t)parent >> 4;
      for (const char*cp = name; cp && *cp; cp += 1)
	    idx = idx * 31 + (unsigned char)*cp;
      idx *= (size_t)2654435761U;
      idx ^= idx >> 15;
      for (idx %= sdf_child_capacity; sdf_children[idx].parent;
           idx = (idx + 1) % sdf_child_capacity) {
	    const struct sdf_child_s*cur = sdf_children + idx;
	    if (cur->parent != parent) continue;
	    if (name ? cur->name && strcmp(cur->name, name) == 0 : !cur->name) break;
      }
      return sdf_children + idx;
}

static void sdf_add_child(vpiHandle parent, char*name, vpiHandle child)
{
      if (2 * sdf_child_count >= sdf_child_capacity) {
	    struct sdf_child_s*old = sdf_children;
	    size_t old_capacity = sdf_child_capacity;
	    sdf_child_capacity = old_capacity ? 2 * old_capacity : 1024;
	    sdf_children = calloc(sdf_child_capacity, sizeof *sdf_children);
	    for (size_t idx = 0; idx < old_capacity; idx += 1)
		  if (old[idx].parent)
			*sdf_find_child(old[idx].parent, old[idx].name) = old[idx];
	    free(old);
      }
      struct sdf_child_s*cur = sdf_find_child(parent, name);
	/* The first scope of a name wins, as in a search. */
      if (cur->parent) {
	    free(name);
	    return;
      }
      cur->parent = parent;
      cur->name = name;
      cur->child = child;
      sdf_child_count += 1;
}

static void sdf_children_clear(void)
{
      for (size_t idx = 0; idx < sdf_child_capacity; idx += 1)
	    free(sdf_children[idx].name);
      free(sdf_children);
      sdf_children = 0;
      sdf_child_count = sdf_child_capacity = 0;
}

static vpiHandle find_scope(vpiHandle scope, const char*name, int type)
{
      if (!sdf_child_capacity || !sdf_find_child(scope, 0)->parent) {
	    vpiHandle iter = vpi_iterate(vpiInternalScope, scope), cur;
	    while (iter && (cur = vpi_scan(iter)))
		  sdf_add_child(scope, strdup(vpi_get_str(vpiName, cur)), cur);
	    sdf_add_child(scope, 0, 0);
      }

      vpiHandle child = sdf_find_child(scope, name)->child;
      if (child && type != vpiInternalScope && vpi_get(vpiType, child) != type)
	    return 0;
      return child;
}

void sdf_warn_file_line(const int sdf_lineno)
{
      vpi_printf("SDF WARNING: %s:%d: loaded from %s:%d: ",
                 sdf_fname, sdf_lineno,
                 vpi_get_str(vpiFile, sdf_callh),
                 (int)vpi_get(vpiLineNo, sdf_callh));
}

/*
 * These functions are called by the SDF parser during parsing to
 * handling items discovered in the parse.
 */

void sdf_clear_instance(void)
{
      sdf_cell_iopaths_clear();
      instance_kind = SDF_NO_INSTANCE;
      sdf_cur_cell = NULL;
      sdf_cur_cell_type_matches = 0;
      wildcard_count = 0;
}

void sdf_select_instance(const char*celltype, const char*cellinst, const int sdf_lineno)
{
      sdf_clear_instance();
      if (!cellinst) {
            instance_kind = SDF_WILDCARD_INSTANCE;
            collect_wildcard_cells(sdf_scope, celltype);
            sdf_cur_cell_type_matches = wildcard_count != 0;
            sdf_total.cells += wildcard_count;
            if (!wildcard_count && sdf_flag_warning)
                  vpi_printf("SDF WARNING: %s:%d: No instance of %s in %s.\n",
                             sdf_fname, sdf_lineno, celltype, vpi_get_str(vpiFullName, sdf_scope));
            return;
      }

      instance_kind = SDF_SINGLE_INSTANCE;
	/* First follow the hierarchical parts of the cellinst name to
	   get to the cell that I'm looking for. The path can lead through
	   generate blocks. */
      vpiHandle scope = sdf_scope;
      char*buffer = strdup(cellinst);
      char*cursor = cellinst[0] ? buffer : 0;
      const char*src = cellinst;
      while (cursor) {
	    src = next_component(&cursor);
	    vpiHandle tmp_scope = find_scope(scope, src, vpiModule);
	    if (tmp_scope == 0 && cursor)
		  tmp_scope = find_scope(scope, src, vpiGenScope);
	    if (tmp_scope == 0) {
		  vpi_printf("SDF ERROR: %s:%d: Cannot find %s in scope %s.\n",
		             sdf_fname, sdf_lineno, src, vpi_get_str(vpiFullName, scope));
		  scope = 0;
		  break;
	    }
	    assert(tmp_scope);
	    scope = tmp_scope;
      }

      sdf_cur_cell = scope;
      if (sdf_cur_cell == 0) {
	    vpi_printf("SDF ERROR: %s:%d: Unable to find %s in scope %s.\n",
	               sdf_fname, sdf_lineno, cellinst, vpi_get_str(vpiFullName, sdf_scope));
	    free(buffer);
	    return;
      }
      sdf_total.cells += 1;

	/* The scope that matches should be a module. */
      if (vpi_get(vpiType,sdf_cur_cell) != vpiModule) {
	    vpi_printf("SDF ERROR: %s:%d: Scope %s in %s is not a module.\n",
	               sdf_fname, sdf_lineno, src, vpi_get_str(vpiFullName, scope));
      }

	/* The matching scope (a module) should have the expected type. */
      if (strcmp(celltype,vpi_get_str(vpiDefName,sdf_cur_cell)) != 0) {
	    vpi_printf("SDF ERROR: %s:%d: Module %s in %s is not a %s; it is a ",
	               sdf_fname, sdf_lineno, src, vpi_get_str(vpiFullName, scope), celltype);
	    vpi_printf("%s\n", vpi_get_str(vpiDefName, sdf_cur_cell));
      } else {
            sdf_cur_cell_type_matches =
                  vpi_get(vpiType, sdf_cur_cell) == vpiModule;
      }
      free(buffer);
}

static const char*edge_str(int vpi_edge)
{
      if (vpi_edge == vpiNoEdge)
	    return "";
      if (vpi_edge == vpiPosedge)
	    return "posedge ";
      if (vpi_edge == vpiNegedge)
	    return "negedge ";
      return "edge.. ";
}

static vpiHandle get_port_handle(char* port_name, const int sdf_lineno)
{
      vpiHandle scope = sdf_cur_cell;
      if (!scope) return 0;
      char*cursor = port_name;
      char*token = next_component(&cursor);

	// Resolve exact local scope names without parsing literal dots again.
      while (cursor) {
	    scope = find_scope(scope, token, vpiInternalScope);
	    if (!scope) {
		  vpi_printf("SDF ERROR: %s:%d: Submodule %s in port path not found!\n", sdf_fname, sdf_lineno, token);
		  return 0;
	    }
	    token = next_component(&cursor);
      }

	// Iterate over ports
      vpiHandle port_i = vpi_iterate(vpiPort, scope) ;
      vpiHandle port;
      vpiHandle port_handle = NULL;

      if (!port_i) return 0;

      while ((port=vpi_scan(port_i)) != NULL) {
	    const char *port_name_ = vpi_get_str(vpiName, port) ;

	    if (strcmp(port_name_, token) == 0) {
		  if (port_handle != NULL) {
			if (sdf_flag_warning) vpi_printf("SDF WARNING: %s:%d: Found multiple matching ports for %s !\n", sdf_fname, sdf_lineno, token);
		  }
		  port_handle = port;
	    }
      }

      return port_handle;
}


static vpiHandle selected_interconnect_bit(vpiHandle port, struct interconnect_port_s endpoint,
                                           const int sdf_lineno)
{
      if (!endpoint.has_index) return port;
      vpiHandle bit = endpoint.index <= INT_MAX
                    ? vpi_handle_by_index(port, (int)endpoint.index) : 0;
      if (!bit)
            vpi_printf("SDF ERROR: %s:%d: INTERCONNECT port %s has no bit [%lu].\n",
                       sdf_fname, sdf_lineno, endpoint.name, endpoint.index);
      return bit;
}

/* port_delay, when given, holds the delays that the load port has of its own
 * from a PORT entry. They are in series with this path, and an absolute
 * INTERCONNECT value is the whole delay from its source, so the path gets
 * what the port delay does not already provide. */
static bool sdf_fill_interconnect(vpiHandle scope, s_vpi_time *values,
                                  const struct sdf_delval_list_s *list,
                                  bool increment, const double *port_delay,
                                  int lineno)
{
      double scale = sdf_delay_scale(scope);
      bool below_port_delay = false;
      for (int idx = 0; idx < list->count; ++idx) {
            values[idx].type = vpiScaledRealTime;
            if (!list->val[idx].defined) continue;

            double value = list->val[idx].value * scale;
            if (increment) value += values[idx].real;
            if (port_delay) {
                  value -= port_delay[idx];
                  if (value < 0.0) {
                        if (sdf_flag_warning && !below_port_delay)
                              vpi_printf("SDF WARNING: %s:%d: INTERCONNECT delay is "
                                         "less than the PORT delay of its load; "
                                         "the PORT delay is used.\n",
                                         sdf_fname, lineno);
                        below_port_delay = true;
                        value = 0.0;
                  }
            }
            if (sdf_flag_inform)
                  vpi_printf("SDF INFO: %s:%d: Putting delay: %f for index %d\n",
                             sdf_fname, lineno, value, idx);
            if (increment && !sdf_effective_delay_ticks(value, scope, NULL)) {
                  vpi_printf("SDF WARNING: %s:%d: INTERCONNECT increment "
                             "is outside the simulation time range; delays unchanged.\n",
                             sdf_fname, lineno);
                  return false;
            }
            values[idx].real = value;
      }
      return true;
}

/* For a vector read/modify/write, read each matching receiver bit. A word
 * read cannot express different retained values. Stage every new value so
 * one out-of-range increment cannot partially update the receiving port. */
static bool sdf_update_interconnect_bits(vpiHandle path, vpiHandle src, vpiHandle dst,
                                         vpiHandle scope, const s_vpi_delay *layout,
                                         const struct sdf_delval_list_s *list,
                                         bool increment, int lineno)
{
      struct bit_update {
            vpiHandle path;
            s_vpi_time values[12];
      };
      unsigned width = vpi_get(vpiSize, dst);
      struct bit_update *bits = calloc(width, sizeof *bits);
      if (!bits) {
            vpi_printf("SDF ERROR: %s:%d: Cannot allocate INTERCONNECT bit delays.\n",
                       sdf_fname, lineno);
            return true;
      }
      vpiHandle src_bits = vpi_iterate(vpiBit, src);
      vpiHandle dst_bits = vpi_iterate(vpiBit, dst);
      bool handled = false;
      bool uniform = true;
      s_vpi_delay delays = *layout;
      for (unsigned idx = 0; idx < width; ++idx) {
            vpiHandle a = src_bits ? vpi_scan(src_bits) : NULL;
            vpiHandle b = dst_bits ? vpi_scan(dst_bits) : NULL;
            if (!a) src_bits = NULL;
            if (!b) dst_bits = NULL;
            bits[idx].path = a && b ? vpi_handle_multi(vpiInterModPath, a, b) : NULL;
            if (!bits[idx].path) goto done;
      }
      handled = true;
      for (unsigned idx = 0; idx < width; ++idx) {
            delays.da = bits[idx].values;
            vpi_get_delays(bits[idx].path, &delays);
            if (!sdf_fill_interconnect(scope, delays.da, list, increment, NULL, lineno))
                  goto done;
            for (int slot = 0; slot < list->count; ++slot)
                  if (delays.da[slot].real != bits[0].values[slot].real) uniform = false;
      }
      if (uniform) {
            delays.da = bits[0].values;
            vpi_put_delays(path, &delays);
      } else {
            for (unsigned idx = 0; idx < width; ++idx) {
                  delays.da = bits[idx].values;
                  vpi_put_delays(bits[idx].path, &delays);
            }
      }
done:
      if (src_bits) vpi_free_object(src_bits);
      if (dst_bits) vpi_free_object(dst_bits);
      free(bits);
      return handled;
}

/* Read the delay a load port has from a PORT entry. */
static bool sdf_get_port_delay(vpiHandle port, double port_delay[12])
{
      bool found = false;
      s_vpi_time values[12] = {{0}};
      s_vpi_delay delays = {0};
      delays.da = values;
      delays.no_of_delays = 12;
      delays.time_type = vpiScaledRealTime;
      vpi_get_delays(port, &delays);
      for (int idx = 0; idx < 12; idx += 1) {
            port_delay[idx] = values[idx].real;
            if (port_delay[idx] != 0.0) found = true;
      }
      return found;
}

/* Move the delay of a load port to the one path that ends there. */
static void sdf_move_port_delay(vpiHandle port, vpiHandle path,
                                const double port_delay[12])
{
      s_vpi_time values[12] = {{0}};
      s_vpi_delay delays = {0};
      delays.da = values;
      delays.no_of_delays = 12;
      delays.time_type = vpiScaledRealTime;
      vpi_get_delays(path, &delays);
      for (int idx = 0; idx < 12; idx += 1) {
            values[idx].type = vpiScaledRealTime;
            values[idx].real += port_delay[idx];
      }
      vpi_put_delays(path, &delays);
      for (int idx = 0; idx < 12; idx += 1) values[idx].real = 0.0;
      vpi_put_delays(port, &delays);
}

static void sdf_interconnect_delays_cell(struct interconnect_port_s port1, struct interconnect_port_s port2,
                             const struct sdf_delval_list_s*delval_list,
                             bool increment,
                             const int sdf_lineno)
{
      struct sdf_delval_list_s expanded;
      bool any_defined = true;
      if (increment) {
            any_defined = false;
            expand_transitions(delval_list, &expanded);
            for (int idx = 0; idx < expanded.count; idx += 1)
                  any_defined = any_defined || expanded.val[idx].defined;
            delval_list = &expanded;
      }


	// Get handles for both ports
      char*name1 = strdup(port1.name);
      char*name2 = strdup(port2.name);
      vpiHandle port1_handle = get_port_handle(name1, sdf_lineno);
      vpiHandle port2_handle = get_port_handle(name2, sdf_lineno);
      free(name1);
      free(name2);
      if (!port1_handle || !port2_handle) {
	    vpi_printf("SDF ERROR: %s:%d: Could not find handles for both ports!\n", sdf_fname, sdf_lineno);
	    return;
      }

      double port_delay[12];
      bool has_port_delay = !increment && !port2.has_index
                         && sdf_get_port_delay(port2_handle, port_delay);
      if (has_port_delay) {
            expand_transitions(delval_list, &expanded);
            delval_list = &expanded;
      }

      port1_handle = selected_interconnect_bit(port1_handle, port1, sdf_lineno);
      port2_handle = selected_interconnect_bit(port2_handle, port2, sdf_lineno);
      if (!port1_handle || !port2_handle) return;

      /* Keep endpoint/index validation even when there is nothing to update.
       * Do not create or rewrite a delay object for an all-null increment. */
      if (!any_defined) return;

      vpiHandle path = vpi_handle_multi(vpiInterModPath, port1_handle, port2_handle);
      if (!path) {
            vpi_printf("SDF ERROR: %s:%d: Could not find intermodpath!\n", sdf_fname, sdf_lineno);
            return;
      }
      if (sdf_flag_inform)
            vpi_printf("SDF INFO: %s:%d: Created a vpiInterModPath\n", sdf_fname, sdf_lineno);

      /* If this source is the only one of the port, the path can take over the
       * delay of the port. A value below the PORT delay then replaces it, and
       * the delay stays one inertial delay instead of two in series. */
      if (has_port_delay && vpi_get(_vpiInterModPathOnlyDriver, path) == 1) {
            sdf_move_port_delay(port2_handle, path, port_delay);
            has_port_delay = false;
      }

      vpiHandle scope = vpi_handle(vpiScope, path);
      s_vpi_time values[12] = {{0}};
      s_vpi_delay delays = {0};
      delays.da = values;
      delays.no_of_delays = delval_list->count;
      delays.time_type = vpiScaledRealTime;

      bool needs_old = increment;
      for (int idx = 0; idx < delval_list->count; ++idx)
            if (!delval_list->val[idx].defined) needs_old = true;
      if (needs_old) {
            if (!port1.has_index && !port2.has_index &&
                vpi_get(vpiSize, port2_handle) > 1 &&
                vpi_get(vpiSize, port1_handle) == vpi_get(vpiSize, port2_handle) &&
                sdf_update_interconnect_bits(path, port1_handle, port2_handle, scope, &delays,
                                             delval_list, increment, sdf_lineno)) return;
            /* A vector without individual paths can still be a single
             * representable delay object. Preserve its existing fields. */
            values[0].real = NAN;
            vpi_get_delays(path, &delays);
            if (!isfinite(values[0].real)) {
                  vpi_printf("SDF ERROR: %s:%d: Cannot read INTERCONNECT; delays unchanged.\n",
                             sdf_fname, sdf_lineno);
                  return;
            }
      }
      if (sdf_fill_interconnect(scope, values, delval_list, increment,
                                has_port_delay ? port_delay : NULL, sdf_lineno)) {
            vpi_put_delays(path, &delays);
            sdf_total.wires += 1;
      }
}

void sdf_interconnect_delays(struct interconnect_port_s port1, struct interconnect_port_s port2,
                             const struct sdf_delval_list_s*delval_list,
                             bool increment,
                             const int sdf_lineno)
{
      if (!sdf_delval_count_ok(delval_list, "INTERCONNECT", sdf_lineno)) return;
      sdf_warn_pulse_limits(delval_list, sdf_lineno);
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_interconnect_delays_cell(port1, port2, delval_list, increment, sdf_lineno);
}

/* PATHPULSEPERCENT limits that wait for the final delays. A percentage is of
 * the delays that the path ends up with, and SDF files normally list it ahead
 * of the IOPATH entries of the same cell, so the percentages are applied once
 * the whole file has been read. Limits that a later entry gives for the same
 * path take precedence, as entries apply in file order. This is an open hash
 * table by path. A limit of NaN is not a percentage (any more). */
struct sdf_percent_s {
      vpiHandle path;
      vpiHandle cell;
      double limit[2][12];
};
static struct sdf_percent_s*sdf_percents;
static size_t sdf_percent_count, sdf_percent_capacity;

static struct sdf_percent_s* sdf_find_percent(vpiHandle path)
{
      if (sdf_percent_capacity == 0) return 0;
      size_t idx = ((size_t)path >> 4) * (size_t)2654435761U;
      for (idx %= sdf_percent_capacity; sdf_percents[idx].path;
           idx = (idx + 1) % sdf_percent_capacity)
	    if (sdf_percents[idx].path == path) break;
      return sdf_percents + idx;
}

static struct sdf_percent_s* sdf_make_percent(vpiHandle path, vpiHandle cell)
{
      if (2 * sdf_percent_count >= sdf_percent_capacity) {
	    struct sdf_percent_s*old = sdf_percents;
	    size_t old_capacity = sdf_percent_capacity;
	    sdf_percent_capacity = old_capacity ? 2 * old_capacity : 64;
	    sdf_percents = calloc(sdf_percent_capacity, sizeof *sdf_percents);
	    for (size_t idx = 0; idx < old_capacity; idx += 1)
		  if (old[idx].path) *sdf_find_percent(old[idx].path) = old[idx];
	    free(old);
      }
      struct sdf_percent_s*cur = sdf_find_percent(path);
      if (!cur->path) {
	    cur->path = path;
	    cur->cell = cell;
	    for (int idx = 0; idx < 12; idx += 1)
		  cur->limit[0][idx] = cur->limit[1][idx] = NAN;
	    sdf_percent_count += 1;
      }
      return cur;
}

/* The simulator applies pulse limits to paths with a scalar destination, or
 * to one bit of a vector. Report this once per entry. */
static void sdf_check_limits_apply(vpiHandle path, const int sdf_lineno)
{
      static int last_lineno;
      static unsigned last_count;
      vpiHandle out = vpi_handle(vpiExpr, vpi_handle(vpiModPathOut, path));
      if (!out || vpi_get(vpiSize, out) <= 1) return;
      if (last_lineno == sdf_lineno && last_count == sdf_unsupported_count) return;
      sdf_unsupported("a pulse limit on a path to a whole vector", sdf_lineno);
      last_lineno = sdf_lineno;
      last_count = sdf_unsupported_count;
}

/* Write one delay list to one module path of the current cell, as IOPATH and
 * DEVICE do. The list replaces the delays, or adds to them inside an
 * INCREMENT block. An empty value () keeps what the path has. Return false,
 * with the path unchanged, when a value does not fit the simulation time.
 *
 * A value written as (delay r-limit e-limit) also sets the pulse limits of
 * its transitions, and an empty limit keeps them. A replacing delay without
 * limits replaces those of an earlier entry too: they return to the default,
 * which is the delay itself (IEEE 1364-2005 16.5). Percentages that wait for
 * the final delays stay, since they were never of the earlier delay.
 *
 * The transitions to and from X follow from the other six unless the list
 * has twelve values. When a replacing list leaves out some of those six, the
 * values that the path has for them count. */
static bool sdf_put_path_delays(vpiHandle path,
                                const struct sdf_delval_list_s*list,
                                const int sdf_lineno)
{
      const bool increment = sdf_increment;
      const double scale = sdf_delay_scale(sdf_cur_cell);
      const double tick = pow(10.0, vpi_get(vpiTimePrecision, 0)
                                    - vpi_get(vpiTimeUnit, sdf_cur_cell));
	/* The delays, the reject limits and the error limits. A limit of
	   infinity stands for the default. */
      struct sdf_delval_list_s part[3], tmp;
      bool has_value = false, has_limit = false, needs_old = increment;
      s_vpi_delay delays;
      struct t_vpi_time da[36];

      for (int which = 0; which < 3; which += 1) {
	    tmp.count = list->count;
	    for (int idx = 0; idx < list->count; idx += 1) {
		  tmp.val[idx] = which == 0 ? list->val[idx]
		               : which == 1 ? list->reject[idx] : list->error[idx];
		  if (tmp.val[idx].defined) {
			if (which == 0) has_value = true;
			else has_limit = true;
		  } else if (which > 0 && !increment && !list->limits[idx]
		             && list->val[idx].defined) {
			tmp.val[idx].defined = 1;
			tmp.val[idx].value = INFINITY;
		  }
	    }
	    expand_transitions(&tmp, &part[which]);
      }
      if (!has_value && !has_limit) return true;
      if (has_limit) sdf_check_limits_apply(path, sdf_lineno);
      for (int idx = 0; idx < 12; idx += 1)
	    if (!part[0].val[idx].defined) needs_old = true;
      const bool derive = !increment && list->count <= 6 && needs_old;

      memset(da, 0, sizeof da);
      delays.da = da;
      delays.no_of_delays = 12;
      delays.time_type = vpiSimTime;
      delays.mtm_flag = 0;
      delays.append_flag = 0;
      delays.pulsere_flag = 1;
      if (needs_old) vpi_get_delays(path, &delays);

      struct sdf_percent_s*percent = sdf_find_percent(path);
      if (percent && !percent->path) percent = 0;
      for (int idx = 0; idx < 12; idx += 1) {
	    for (int which = 0; which < 3; which += 1) {
		  struct t_vpi_time*cur = da + 3*idx + which;
		  const struct sdf_delay_s*val = &part[which].val[idx];
		  cur->type = vpiSimTime;
		  if (!val->defined) {
			  /* Suppressing a limit keeps it, also as a default
			     that follows the delay. */
			if (which > 0) cur->type = vpiSuppressTime;
			continue;
		  }
		  if (isinf(val->value)) {
			  /* A limit above the delay acts as the delay. */
			cur->high = cur->low = 0xffffffff;
			continue;
		  }
		  double value = val->value * scale;
		  if (increment) value += tick * (4294967296.0 * cur->high + cur->low);
		  if (!sdf_effective_delay_ticks(value, sdf_cur_cell, cur))
			return false;
	    }
      }
      if (percent && has_limit)
	    for (int which = 0; which < 2; which += 1)
		  for (int idx = 0; idx < 12; idx += 1)
			if (part[1+which].val[idx].defined &&
			    !isinf(part[1+which].val[idx].value))
			      percent->limit[which][idx] = NAN;

      for (int idx = 0; idx < 6 && derive; idx += 1) {
	    const unsigned left = x_left[idx], right = x_right[idx];
	    for (int which = 0; which < 3; which += 1) {
		  const struct sdf_delval_list_s*from = &part[which];
		    /* Nothing new, or done above from two new values. */
		  if (from->val[left].defined == from->val[right].defined) continue;
		  const struct t_vpi_time*a = da + 3*left + which;
		  const struct t_vpi_time*b = da + 3*right + which;
		  struct t_vpi_time*cur = da + 3*(6+idx) + which;
		  const struct sdf_delay_s*given = from->val[left].defined
		                 ? &from->val[left] : &from->val[right];
		  const bool less = a->high < b->high
		                 || (a->high == b->high && a->low < b->low);
		  if (isinf(given->value)) cur->high = cur->low = 0xffffffff;
		  else *cur = less == x_use_max[idx] ? *b : *a;
		  cur->type = vpiSimTime;
	    }
      }

      vpi_put_delays(path, &delays);
      sdf_total.paths += 1;
      return true;
}

/* DEVICE annotates every module path that ends at the named output, or
 * every module path of the cell when no output is named (IEEE 1364-2005
 * Table 16-1). A cell without module paths would need the delay on the
 * primitives that drive its outputs, which is not supported. */
static void sdf_device_delays_cell(const struct sdf_path_port*port,
                                   const struct sdf_delval_list_s*delval_list,
                                   const int sdf_lineno)
{
      vpiHandle iter, path;
      int match_count = 0;
      char suffix[32] = "";

      if (sdf_cur_cell == 0) return;

      if (port) path_index_suffix(*port, suffix);
      iter = vpi_iterate(vpiModPath, sdf_cur_cell);
      if (iter) while ( (path = vpi_scan(iter)) ) {
	    vpiHandle path_out = vpi_handle(vpiExpr, vpi_handle(vpiModPathOut, path));
	    if (port && !path_terminal_matches(*port, path_out)) continue;
	    if (!sdf_put_path_delays(path, delval_list, sdf_lineno))
		  vpi_printf("SDF WARNING: %s:%d: DEVICE %s%s%sin %s is outside "
		             "the simulation time range; delays unchanged.\n",
		             sdf_fname, sdf_lineno, port ? port->name : "",
		             suffix, port ? " " : "",
		             vpi_get_str(vpiFullName, sdf_cur_cell));
	    match_count += 1;
      }

      if (match_count == 0) {
	    vpi_printf("SDF ERROR: %s:%d: Unable to match DEVICE %s%s%sin %s: "
	               "no module path to annotate.\n", sdf_fname, sdf_lineno,
	               port ? port->name : "", suffix, port ? " " : "",
	               vpi_get_str(vpiFullName, sdf_cur_cell));
      }
}

void sdf_device_delays(const struct sdf_path_port*port,
                       const struct sdf_delval_list_s*delval_list,
                       const int sdf_lineno)
{
      if (!sdf_delval_count_ok(delval_list, "DEVICE", sdf_lineno)) return;
      for (size_t idx = 0; select_record_target(idx); idx += 1)
	    sdf_device_delays_cell(port, delval_list, sdf_lineno);
}

/* PORT is the delay of an input port from every source that drives it. VVP
 * keeps it as one delay in the port itself. An absolute value replaces
 * what any earlier INTERCONNECT entry gave the paths that end at the port,
 * so those are cleared; an increment adds to all of them, which the delay
 * in the port does on its own. */
static void sdf_port_delays_cell(struct interconnect_port_s port,
                                 const struct sdf_delval_list_s*delval_list,
                                 bool increment, const int sdf_lineno)
{
      struct sdf_delval_list_s expanded;
      bool any_defined = false;
      s_vpi_delay delays;
      struct t_vpi_time delay_vals[12];

      if (sdf_cur_cell == 0) return;

      char*name = strdup(port.name);
      vpiHandle handle = get_port_handle(name, sdf_lineno);
      free(name);
      if (!handle) {
	    vpi_printf("SDF ERROR: %s:%d: Unable to find port %s for PORT in %s\n",
	               sdf_fname, sdf_lineno, port.name,
	               vpi_get_str(vpiFullName, sdf_cur_cell));
	    return;
      }
      if (port.has_index || vpi_get(vpiSize, handle) != 1
          || vpi_get(vpiDirection, handle) != vpiInput) {
	    vpi_printf("SDF WARNING: %s:%d: PORT is supported only on a scalar "
	               "input port; %s in %s is not annotated.\n",
	               sdf_fname, sdf_lineno, port.name,
	               vpi_get_str(vpiFullName, sdf_cur_cell));
	    return;
      }

      if (increment) {
	    expand_transitions(delval_list, &expanded);
	    delval_list = &expanded;
      }
      for (int idx = 0; idx < delval_list->count; idx += 1)
	    any_defined = any_defined || delval_list->val[idx].defined;
      if (!any_defined) return;

      const double scale = sdf_delay_scale(vpi_handle(vpiScope, handle));
      memset(delay_vals, 0, sizeof delay_vals);
      delays.da = delay_vals;
      delays.no_of_delays = delval_list->count;
      delays.time_type = vpiScaledRealTime;
      delays.mtm_flag = 0;
      delays.append_flag = 0;
      delays.pulsere_flag = 0;
      vpi_get_delays(handle, &delays);
      for (int idx = 0; idx < delval_list->count; idx += 1) {
	    delay_vals[idx].type = vpiScaledRealTime;
	    if (!delval_list->val[idx].defined) continue;
	    double val = delval_list->val[idx].value * scale;
	    if (increment) val += delay_vals[idx].real;
	    delay_vals[idx].real = val;
      }
      vpi_put_delays(handle, &delays);
      sdf_total.wires += 1;
      if (sdf_flag_inform)
	    vpi_printf("SDF INFO: %s:%d: PORT %s annotated\n",
	               sdf_fname, sdf_lineno, port.name);

      if (increment) return;
      vpiHandle paths = vpi_iterate(vpiInterModPath, handle);
      vpiHandle path;
      while (paths && (path = vpi_scan(paths))) {
	    struct t_vpi_time zero;
	    memset(&zero, 0, sizeof zero);
	    zero.type = vpiScaledRealTime;
	    delays.da = &zero;
	    delays.no_of_delays = 1;
	    vpi_put_delays(path, &delays);
      }
}

void sdf_port_delays(struct interconnect_port_s port,
                     const struct sdf_delval_list_s*delval_list,
                     bool increment, const int sdf_lineno)
{
      if (!sdf_delval_count_ok(delval_list, "PORT", sdf_lineno)) return;
      sdf_warn_pulse_limits(delval_list, sdf_lineno);
      for (size_t idx = 0; select_record_target(idx); idx += 1)
	    sdf_port_delays_cell(port, delval_list, increment, sdf_lineno);
}

/* PATHPULSE gives the pulse limits of a module path in time units and
 * PATHPULSEPERCENT as a percentage of each transition delay. Neither
 * changes a delay. */
static void sdf_pathpulse_cell(bool percent, const struct sdf_path_s*ends,
                               const struct sdf_delay_s limit[2],
                               const int sdf_lineno)
{
      vpiHandle iter, path;
      int match_count = 0;
      const double scale = sdf_delay_scale(sdf_cur_cell);

      iter = vpi_iterate(vpiModPath, sdf_cur_cell);
      if (iter) while ( (path = vpi_scan(iter)) ) {
	    s_vpi_delay delays;
	    struct t_vpi_time da[36];

	    if (ends->src.name) {
		  vpiHandle path_in = vpi_handle(vpiExpr, vpi_handle(vpiModPathIn, path));
		  vpiHandle path_out = vpi_handle(vpiExpr, vpi_handle(vpiModPathOut, path));
		  if (!path_terminal_matches(ends->src, path_in)) continue;
		  if (!path_terminal_matches(ends->dst, path_out)) continue;
	    }
	    match_count += 1;
	    sdf_check_limits_apply(path, sdf_lineno);

	    struct sdf_percent_s*later = percent ? sdf_make_percent(path, sdf_cur_cell)
	                                         : sdf_find_percent(path);
	    if (later && later->path)
		  for (int which = 0; which < 2; which += 1)
			for (int idx = 0; idx < 12 && limit[which].defined; idx += 1)
			      later->limit[which][idx] = percent ? limit[which].value : NAN;
	    if (percent) continue;

	    memset(da, 0, sizeof da);
	    delays.da = da;
	    delays.no_of_delays = 12;
	    delays.time_type = vpiScaledRealTime;
	    delays.mtm_flag = 0;
	    delays.append_flag = 0;
	    delays.pulsere_flag = 1;
	    vpi_get_delays(path, &delays);
	    for (int idx = 0; idx < 12; idx += 1)
		  for (int which = 0; which < 2; which += 1)
			da[3*idx+1+which].real = limit[which].defined
			                       ? limit[which].value * scale : NAN;
	    vpi_put_delays(path, &delays);
      }

      if (match_count == 0) {
	    const char*kind = percent ? "PATHPULSEPERCENT" : "PATHPULSE";
	    if (ends->src.name) {
		  char src_suffix[32], dst_suffix[32];
		  vpi_printf("SDF ERROR: %s:%d: Unable to match %s %s%s -> %s%s in %s\n",
		             sdf_fname, sdf_lineno, kind,
		             ends->src.name, path_index_suffix(ends->src, src_suffix),
		             ends->dst.name, path_index_suffix(ends->dst, dst_suffix),
		             vpi_get_str(vpiFullName, sdf_cur_cell));
	    } else {
		  vpi_printf("SDF ERROR: %s:%d: Unable to match %s in %s\n",
		             sdf_fname, sdf_lineno, kind,
		             vpi_get_str(vpiFullName, sdf_cur_cell));
	    }
      }
}

void sdf_pathpulse(bool percent, struct sdf_path_s ends,
                   struct sdf_delay_s reject, struct sdf_delay_s error,
                   const int sdf_lineno)
{
	/* A single limit is both the reject and the error limit. */
      if (!error.defined) error = reject;
      if (!reject.defined && !error.defined) return;
      if ((reject.defined && (!isfinite(reject.value) || reject.value < 0.0)) ||
          (error.defined && (!isfinite(error.value) || error.value < 0.0))) {
	    vpi_printf("SDF ERROR: %s:%d: invalid pulse limit\n",
	               sdf_fname, sdf_lineno);
	    return;
      }

      const struct sdf_delay_s limit[2] = {reject, error};
      for (size_t idx = 0; select_record_target(idx); idx += 1)
	    if (sdf_cur_cell) sdf_pathpulse_cell(percent, &ends, limit, sdf_lineno);
}

static void sdf_apply_pathpulse_percent(void)
{
      for (size_t cur = 0; cur < sdf_percent_capacity; cur += 1) {
	    const struct sdf_percent_s*percent = sdf_percents + cur;
	    if (!percent->path) continue;
	    s_vpi_delay delays;
	    struct t_vpi_time da[36];
	    memset(da, 0, sizeof da);
	    delays.da = da;
	    delays.no_of_delays = 12;
	    delays.time_type = vpiScaledRealTime;
	    delays.mtm_flag = 0;
	    delays.append_flag = 0;
	    delays.pulsere_flag = 1;
	    vpi_get_delays(percent->path, &delays);
	    for (int idx = 0; idx < 12; idx += 1)
		  for (int which = 0; which < 2; which += 1)
			da[3*idx+1+which].real = 0.01 * percent->limit[which][idx]
			                              * da[3*idx].real;
	    vpi_put_delays(percent->path, &delays);
      }
      free(sdf_percents);
      sdf_percents = 0;
      sdf_percent_count = sdf_percent_capacity = 0;
}

static void sdf_cond_iopath_delays_cell(const char*key, bool ifnone, struct sdf_path_port src, struct sdf_path_port dst,
                       const struct sdf_delval_list_s*delval_list,
                       const int sdf_lineno)
{
      vpiHandle iter, path;
      int match_count = 0;
      char src_suffix[32], dst_suffix[32];

      if (sdf_cur_cell == 0)
	    return;

      iter = vpi_iterate(vpiModPath, sdf_cur_cell);

	/* Search for the modpath that matches the IOPATH by looking
	   for the modpath that uses the same ports as the ports that
	   the parser has found. */
      if (iter) while ( (path = vpi_scan(iter)) ) {
	    vpiHandle path_t_in = vpi_handle(vpiModPathIn,path);
	    vpiHandle path_t_out = vpi_handle(vpiModPathOut,path);

	    vpiHandle path_in = vpi_handle(vpiExpr,path_t_in);
	    vpiHandle path_out = vpi_handle(vpiExpr,path_t_out);

	    if (!path_terminal_matches(src, path_in))
		  continue;
	      /* The edge type must match too. But note that if this
	         IOPATH has no edge, then it matches with all edges of
	         the modpath object. */
/* --> Is this correct in the context of the 10, 01, etc. edges? */
	    if (src.edge != vpiNoEdge && vpi_get(vpiEdge,path_t_in) != src.edge)
		  continue;

	      /* If the dst name doesn't match, go on. */
	    if (!path_terminal_matches(dst, path_out))
		  continue;

            /* A COND names the original source condition, independently of
               its current value. Never fall back to an endpoint-only match. */
            if (ifnone && !vpi_get(vpiModPathHasIfNone, path)) continue;
            if (key) {
                  const char*condition = vpi_get_str(_vpiModPathCondition, path);
                  if (!condition || strcmp(key, condition) != 0) continue;
            }

	      /* Ah, this must be a match! */
	    if (!sdf_put_path_delays(path, delval_list, sdf_lineno))
		  vpi_printf("SDF WARNING: %s:%d: IOPATH %s%s -> %s%s in %s is outside "
		             "the simulation time range; delays unchanged.\n",
		             sdf_fname, sdf_lineno,
		             src.name, path_index_suffix(src, src_suffix),
		             dst.name, path_index_suffix(dst, dst_suffix),
		             vpi_get_str(vpiFullName, sdf_cur_cell));
	    match_count += 1;
      }

      if (match_count == 0) {
	    vpi_printf("SDF ERROR: %s:%d: Unable to match %sModPath %s%s%s -> %s%s in %s\n",
	               sdf_fname, sdf_lineno,
	               ifnone ? "CONDELSE " : "", edge_str(src.edge),
	               src.name, path_index_suffix(src, src_suffix),
	               dst.name, path_index_suffix(dst, dst_suffix),
	               vpi_get_str(vpiFullName, sdf_cur_cell));
      }
}

void sdf_cond_iopath_delays(const char*key, bool ifnone, struct sdf_path_port src, struct sdf_path_port dst,
                       const struct sdf_delval_list_s*delval_list,
                       const int sdf_lineno)
{
      if (!sdf_delval_count_ok(delval_list, "IOPATH", sdf_lineno)) return;
      if (!key && !ifnone && !sdf_increment)
            sdf_note_iopath(src, dst, delval_list, sdf_lineno);
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_cond_iopath_delays_cell(key, ifnone, src, dst, delval_list, sdf_lineno);
}

static void check_command_line_args(void)
{
      struct t_vpi_vlog_info vlog_info;
      int idx;

      static int sdf_command_line_done = 0;
      if (sdf_command_line_done)
	    return;

      vpi_get_vlog_info(&vlog_info);

      for (idx = 0 ;  idx < vlog_info.argc ;  idx += 1) {
	    if (strcmp(vlog_info.argv[idx],"-sdf-warn") == 0) {
		  sdf_flag_warning = 1;

	    } else if (strcmp(vlog_info.argv[idx],"-sdf-info") == 0) {
		  sdf_flag_inform = 1;

	    } else if (strcmp(vlog_info.argv[idx],"-sdf-summary") == 0) {
		  sdf_flag_summary = 1;

	    } else if (strcmp(vlog_info.argv[idx],"-sdf-verbose") == 0) {
		  sdf_flag_warning = 1;
		  sdf_flag_inform = 1;
	    }
      }

      sdf_command_line_done = 1;
}

static PLI_INT32 sys_sdf_annotate_compiletf(ICARUS_VPI_CONST PLI_BYTE8*name)
{
      vpiHandle callh = vpi_handle(vpiSysTfCall,0);
      vpiHandle argv = vpi_iterate(vpiArgument, callh);
      vpiHandle module;

      check_command_line_args();

	/* Check that we have a file name argument. */
      if (argv == 0) {
	    vpi_printf("SDF ERROR: %s:%d: ", vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
	    vpi_printf("%s requires a file name argument.\n", name);
	    vpip_set_return_value(1);
	    vpi_control(vpiFinish, 1);
	    return 0;
      }
      if (! is_string_obj(vpi_scan(argv))) {
	    vpi_printf("SDF ERROR: %s:%d: ", vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
	    vpi_printf("%s's file name must be a string.\n", name);
	    vpip_set_return_value(1);
	    vpi_control(vpiFinish, 1);
      }

	/* The module argument is optional. */
      module = vpi_scan(argv);
      if (module == 0) return 0;
      if (vpi_get(vpiType, module) != vpiModule) {
	    vpi_printf("SDF ERROR: %s:%d: ", vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
	    vpi_printf("%s's second argument must be a module instance.\n",
	               name);
	    vpip_set_return_value(1);
	    vpi_control(vpiFinish, 1);
      }

	/* Warn the user that we only use the first two arguments. */
      if (vpi_scan(argv) != 0) {
	    vpi_printf("SDF WARNING: %s:%d: ", vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
	    vpi_printf("%s currently only uses the first two argument.\n",
	               name);
	    vpi_free_object(argv);
      }

      return 0;
}

/* Check the same scope-precision rounding and global tick range used by
 * the single-limit timing object's vpi_put_delays implementation. The VPI setter returns
 * void, so reject an unrepresentable SDF value before reporting annotation. */
static int sdf_tchk_limit_valid(double value, vpiHandle scope)
{
      if (!scope || !isfinite(value) || value < 0) return 0;
      int precision = vpi_get(vpiTimePrecision, scope);
      int local_shift = vpi_get(vpiTimeUnit, scope) - precision;
      int global_shift = precision - vpi_get(vpiTimePrecision, 0);
      if (local_shift < 0 || global_shift < 0) return 0;
      double scaled = value * pow(10.0, local_shift);
      if (!isfinite(scaled)) return 0;
      double rounded = floor(scaled + 0.5);
      long double total = (long double)rounded * powl(10.0L, global_shift);
      return isfinite(total) && total < ldexpl(1.0L, 64);
}

/* Match the supported source expression, not its value at annotation time.
 * An absent SDF condition is a wildcard; an explicit one requires the same
 * local scalar signal and expression form on that timing-check terminal. */
static int sdf_tchk_condition_matches(vpiHandle term,
                                     struct sdf_tchk_condition_s condition)
{
      if (condition.kind == SDF_TCHK_COND_NONE) return 1;
      vpiHandle expression = vpi_handle(vpiCondition, term);
      if (!expression) return 0;
      vpiHandle signal = expression;
      if (condition.kind == SDF_TCHK_COND_EQ0 ||
          condition.kind == SDF_TCHK_COND_EQ1) {
            if (vpi_get(vpiType, expression) != vpiOperation ||
                vpi_get(vpiOpType, expression) != vpiCaseEqOp) return 0;
            vpiHandle operands = vpi_iterate(vpiOperand, expression);
            vpiHandle operand, pair[2];
            unsigned count = 0;
            while (operands && (operand = vpi_scan(operands))) {
                  if (count == 2) {
                        vpi_free_object(operands);
                        return 0;
                  }
                  pair[count++] = operand;
            }
            if (count != 2 || vpi_get(vpiType, pair[1]) != vpiConstant ||
                vpi_get(vpiSize, pair[1]) != 1) return 0;
            s_vpi_value value;
            value.format = vpiScalarVal;
            vpi_get_value(pair[1], &value);
            int wanted = condition.kind == SDF_TCHK_COND_EQ0 ? vpi0 : vpi1;
            if (value.value.scalar != wanted) return 0;
            signal = pair[0];
      } else if (condition.kind != SDF_TCHK_COND_BARE) return 0;
      int type = vpi_get(vpiType, signal);
      if ((type != vpiNet && type != vpiReg) || vpi_get(vpiSize, signal) != 1)
            return 0;
      const char* name = vpi_get_str(vpiName, signal);
      return name && !strcmp(condition.name, name);
}

/* An SDF port matches the terminal of that name. The single-bit checks made
 * from a vector terminal have terminals named "d[3]"; a port without an
 * index matches every bit of such a terminal. */
static int sdf_tchk_port_name_matches(const char*port, const char*terminal)
{
      size_t len = strlen(port);
      if (!terminal || strncmp(port, terminal, len) != 0) return 0;
      if (terminal[len] == 0) return 1;
      if (terminal[len] != '[' || strchr(port, '[')) return 0;
      const char*cp = terminal + len + 1;
      if (*cp == '-') cp += 1;
      if (!isdigit((unsigned char)*cp)) return 0;
      while (isdigit((unsigned char)*cp)) cp += 1;
      return cp[0] == ']' && cp[1] == 0;
}

static int sdf_tchk_terminal_matches(vpiHandle check, int role,
                                    struct sdf_tchk_port_s event)
{
      struct port_with_edge_s port = event.port;
      vpiHandle term = vpi_handle(role, check);
      if (!term || (port.vpi_edge != vpiNoEdge &&
                    vpi_get(vpiEdge, term) != port.vpi_edge)) return 0;
      vpiHandle signal = vpi_handle(vpiExpr, term);
      return signal &&
            sdf_tchk_port_name_matches(port.string_val, vpi_get_str(vpiName, signal)) &&
            sdf_tchk_condition_matches(term, event.condition);
}

/* Single-limit matching follows the timing-check object/terminal scheme
 * introduced by Leo Moser's timingcheck-width work. Values use the SDF header
 * timescale; object type prevents WIDTH/PERIOD cross-binding. */
static void sdf_single_limit_cell(int check_type, const char* check_name,
                             struct sdf_tchk_port_s event,
                             struct sdf_delay_s limit, int lineno)
{
      int edge = event.port.vpi_edge;
      const char* reference = event.port.string_val;
      if (!reference || event.condition.kind == SDF_TCHK_COND_UNSUPPORTED) {
            vpi_printf("SDF WARNING: %s:%d: Unsupported event form for %s. Skipping this entry.\n",
                       sdf_fname, lineno, check_name);
            return;
      }
      if (!sdf_cur_cell || !limit.defined ||
          (check_type == vpiPeriod && !sdf_cur_cell_type_matches)) return;
      if (!isfinite(limit.value) || limit.value < 0) {
            vpi_printf("SDF ERROR: %s:%d: invalid %s limit\n", sdf_fname, lineno, check_name);
            return;
      }
      vpiHandle checks = vpi_iterate(vpiTchk, sdf_cur_cell);
      vpiHandle check;
      unsigned matches = 0;
      while (checks && (check = vpi_scan(checks))) {
            if (vpi_get(vpiTchkType, check) != check_type ||
                !sdf_tchk_terminal_matches(check, vpiTchkRefTerm, event)) continue;
            /* Count object bindings, not successful value updates. */
            matches += 1;
            vpiHandle scope = vpi_handle(vpiScope, check);
            double scaled_limit = limit.value * sdf_delay_scale(scope);
            if (!sdf_tchk_limit_valid(scaled_limit, scope)) {
                  vpi_printf("SDF ERROR: %s:%d: unrepresentable %s limit for %s\n",
                             sdf_fname, lineno, check_name, reference);
                  continue;
            }
            s_vpi_time value;
            s_vpi_delay delays;
            memset(&value, 0, sizeof value);
            memset(&delays, 0, sizeof delays);
            value.type = vpiScaledRealTime;
            value.real = scaled_limit;
            delays.da = &value;
            delays.no_of_delays = 1;
            delays.time_type = vpiScaledRealTime;
            vpi_put_delays(check, &delays);
            sdf_total.checks += 1;
            if (sdf_flag_inform)
                  vpi_printf("SDF INFO: %s:%d: %s %s limit %g\n",
                             sdf_fname, lineno, check_name, reference, value.real);
      }
      if (!matches)
            vpi_printf("SDF ERROR: %s:%d: Unable to match %s %s%s in %s\n",
                       sdf_fname, lineno, check_name, edge_str(edge), reference,
                       vpi_get_str(vpiFullName, sdf_cur_cell));
}

static void sdf_single_limit(int check_type, const char* check_name,
                             struct sdf_tchk_port_s event,
                             struct sdf_delay_s limit, int lineno)
{
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_single_limit_cell(check_type, check_name, event, limit, lineno);
}

/* (SKEW ref data v) sets the limit of $skew and $timeskew checks,
 * (BIDIRECTSKEW ref data v1 v2) the two limits of $fullskew, and
 * (NOCHANGE ref data v1 v2) the start and end edge offsets of $nochange,
 * which may be negative. A value the entry leaves empty keeps the limit of
 * the check. */
static void sdf_skew_limits_cell(int check_type, const char* check_name,
                                 struct sdf_tchk_port_s reference,
                                 struct sdf_tchk_port_s data,
                                 struct sdf_delay_s first, struct sdf_delay_s second,
                                 int lineno)
{
      if (!reference.port.string_val || !data.port.string_val ||
          reference.condition.kind == SDF_TCHK_COND_UNSUPPORTED ||
          data.condition.kind == SDF_TCHK_COND_UNSUPPORTED) {
            vpi_printf("SDF WARNING: %s:%d: Unsupported event form for %s. Skipping this entry.\n",
                       sdf_fname, lineno, check_name);
            return;
      }
      if (!sdf_cur_cell) return;
      vpiHandle checks = vpi_iterate(vpiTchk, sdf_cur_cell);
      vpiHandle check;
      unsigned matches = 0;
      int invalid_reported = 0;
      while (checks && (check = vpi_scan(checks))) {
            int type = vpi_get(vpiTchkType, check);
            if (type != check_type && !(check_type == vpiSkew && type == vpiTimeskew))
                  continue;
            if (!sdf_tchk_terminal_matches(check, vpiTchkRefTerm, reference) ||
                !sdf_tchk_terminal_matches(check, vpiTchkDataTerm, data)) continue;
            matches += 1;
            vpiHandle scope = vpi_handle(vpiScope, check);
            double scale = sdf_delay_scale(scope);
            int count = check_type == vpiSkew ? 1 : 2;
            s_vpi_time values[2];
            s_vpi_delay delays;
            memset(values, 0, sizeof values);
            memset(&delays, 0, sizeof delays);
            delays.da = values;
            delays.no_of_delays = count;
            delays.time_type = vpiScaledRealTime;
            vpi_get_delays(check, &delays);
            if (first.defined) values[0].real = first.value * scale;
            if (count == 2 && second.defined) values[1].real = second.value * scale;
            int valid = 1;
            for (int idx = 0; idx < count; idx += 1) {
                  double value = values[idx].real;
                  if (check_type == vpiNoChange) value = fabs(value);
                  if (!sdf_tchk_limit_valid(value, scope)) valid = 0;
            }
            if (!valid) {
                  /* One entry can match several checks (each bit of a
                   * vector terminal, $skew and $timeskew): report once. */
                  if (!invalid_reported)
                        vpi_printf("SDF ERROR: %s:%d: invalid %s value for %s %s in %s; "
                                   "the limit is not changed.\n",
                                   sdf_fname, lineno, check_name,
                                   reference.port.string_val, data.port.string_val,
                                   vpi_get_str(vpiFullName, sdf_cur_cell));
                  invalid_reported = 1;
                  continue;
            }
            vpi_put_delays(check, &delays);
            sdf_total.checks += 1;
            if (sdf_flag_inform)
                  vpi_printf("SDF INFO: %s:%d: %s %s %s values %g %g\n",
                             sdf_fname, lineno, check_name,
                             reference.port.string_val, data.port.string_val,
                             values[0].real, count == 2 ? values[1].real : 0.0);
      }
      if (!matches)
            vpi_printf("SDF ERROR: %s:%d: Unable to match %s %s%s %s%s in %s\n",
                       sdf_fname, lineno, check_name,
                       edge_str(reference.port.vpi_edge), reference.port.string_val,
                       edge_str(data.port.vpi_edge), data.port.string_val,
                       vpi_get_str(vpiFullName, sdf_cur_cell));
}

void sdf_skew_limits(int check_type, struct sdf_tchk_port_s reference,
                     struct sdf_tchk_port_s data,
                     struct sdf_delay_s first, struct sdf_delay_s second, int lineno)
{
      const char* check_name = check_type == vpiSkew ? "SKEW"
                             : check_type == vpiFullskew ? "BIDIRECTSKEW" : "NOCHANGE";
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_skew_limits_cell(check_type, check_name, reference, data,
                                 first, second, lineno);
}

void sdf_width_limits(struct sdf_tchk_port_s reference,
                      struct sdf_delay_s limit, int lineno)
{
      sdf_single_limit(vpiWidth, "WIDTH", reference, limit, lineno);
}

void sdf_period_limits(struct sdf_tchk_port_s reference,
                       struct sdf_delay_s limit, int lineno)
{
      sdf_single_limit(vpiPeriod, "PERIOD", reference, limit, lineno);
}

/* A single entry can match both standalone and combined checks. Report a
 * negative standalone component once per instance. */
struct sdf_negative_reports {
      bool standalone[2];
};

/* Write the limits of one matched check. The values use the SDF timescale;
 * first/second are (SETUP, HOLD) or (RECOVERY, REMOVAL).
 *
 * A combined $setuphold or $recrem takes both values as signed scaled reals.
 * A slot the record omits is passed as NaN, which keeps that limit of the
 * object exactly. Negative limits are legal there: VVP delays the terminals
 * of the checks that share them once the whole file has been read, so the
 * order of the entries and the time of the $sdf_annotate call do not matter.
 *
 * A standalone check has no delayed terminals, so a negative limit there is
 * replaced by zero. */
static bool sdf_put_two_event_limits(vpiHandle check, int target, vpiHandle scope,
                                     struct sdf_delay_s first, struct sdf_delay_s second,
                                     const char*name, int lineno,
                                     struct sdf_negative_reports *reported)
{
      bool sh = target == vpiSetupHold || target == vpiSetup || target == vpiHold;
      bool combined = target == vpiSetupHold || target == vpiRecrem;
      unsigned standalone_slot = target == vpiHold || target == vpiRemoval;
      const char *component[] = {sh ? "SETUP" : "RECOVERY", sh ? "HOLD" : "REMOVAL"};
      double scale = sdf_delay_scale(scope);
      struct sdf_delay_s limit[2] = {first, second};
      s_vpi_time values[2];
      s_vpi_delay delays;
      memset(values, 0, sizeof values);
      memset(&delays, 0, sizeof delays);
      delays.da = values;
      delays.time_type = vpiScaledRealTime;

      for (unsigned slot = 0; slot < 2; ++slot) {
            if (!combined && slot != standalone_slot) continue;
            double scaled = limit[slot].defined ? limit[slot].value * scale : NAN;
            if (!combined && scaled < 0.0) {
                  if (!reported->standalone[slot]) {
                        vpi_printf("SDF ERROR: %s:%d: negative %s limit on standalone %s in %s; using zero.\n",
                                   sdf_fname, lineno, component[slot], component[slot],
                                   vpi_get_str(vpiFullName, scope));
                        reported->standalone[slot] = true;
                  }
                  scaled = 0.0;
            }
            if (limit[slot].defined && !sdf_tchk_limit_valid(fabs(scaled), scope)) {
                  vpi_printf("SDF ERROR: %s:%d: unrepresentable %s limit\n",
                             sdf_fname, lineno, name);
                  return false;
            }
            unsigned da = combined ? slot : 0;
            values[da].type = vpiScaledRealTime;
            values[da].real = scaled;
      }
      delays.no_of_delays = combined ? 2 : 1;
      vpi_put_delays(check, &delays);
      sdf_total.checks += 1;
      return true;
}

/* One entry may set several checks of a cell, so say which one it was. */
static void sdf_inform_two_event_check(vpiHandle check, int target, vpiHandle scope,
                                       int combined, const char* name,
                                       const char* from, const char* to,
                                       double limit, int lineno)
{
      const char* task = target == vpiSetup ? "$setup" :
                         target == vpiHold ? "$hold" :
                         target == vpiSetupHold ? "$setuphold" :
                         target == vpiRecovery ? "$recovery" :
                         target == vpiRemoval ? "$removal" : "$recrem";

      if (limit < 0.0 && target != vpiSetupHold && target != vpiRecrem) limit = 0.0;
      vpi_printf("SDF INFO: %s:%d: %s %s -> %s ", sdf_fname, lineno, name, from, to);
      if (combined) vpi_printf("annotated");
      else vpi_printf("limit %g", limit);
      vpi_printf(" (%s in %s", task, vpi_get_str(vpiFullName, scope));
      vpi_printf(", line %d)\n", (int)vpi_get(vpiLineNo, check));
}

/* SDF lists asynchronous reference before clock/data for RECOVERY, REMOVAL
 * and RECREM.
 * Standard cross-mapping updates standalone checks and the corresponding
 * combined limit slots. An omitted slot retains the existing object value. */
static void sdf_recovery_removal_values_cell(int check_type, struct sdf_tchk_port_s reference,
                                  struct sdf_tchk_port_s data,
                                  struct sdf_delay_s recovery,
                                  struct sdf_delay_s removal, int lineno)
{
      const char* name = check_type == vpiRecovery ? "RECOVERY" :
                         check_type == vpiRemoval ? "REMOVAL" : "RECREM";
      assert(check_type == vpiRecovery || check_type == vpiRemoval ||
             check_type == vpiRecrem);
      if (!data.port.string_val || !reference.port.string_val ||
          data.condition.kind == SDF_TCHK_COND_UNSUPPORTED ||
          reference.condition.kind == SDF_TCHK_COND_UNSUPPORTED) {
            vpi_printf("SDF WARNING: %s:%d: conditional or hierarchical %s event not supported.\n",
                       sdf_fname, lineno, name);
            return;
      }
      if (!sdf_cur_cell || !sdf_cur_cell_type_matches ||
          (!recovery.defined && !removal.defined)) return;
      if ((recovery.defined && !isfinite(recovery.value)) ||
          (removal.defined && !isfinite(removal.value))) {
            vpi_printf("SDF ERROR: %s:%d: invalid %s limit\n",
                       sdf_fname, lineno, name);
            return;
      }
      vpiHandle checks = vpi_iterate(vpiTchk, sdf_cur_cell);
      vpiHandle check;
      unsigned matches = 0;
      struct sdf_negative_reports reported = {0};
      while (checks && (check = vpi_scan(checks))) {
            int target = vpi_get(vpiTchkType, check);
            if (target != vpiRecrem && target != vpiRecovery && target != vpiRemoval)
                  continue;
            if (check_type != vpiRecrem && target != check_type &&
                target != vpiRecrem) continue;
            if ((target == vpiRecovery && !recovery.defined) ||
                (target == vpiRemoval && !removal.defined)) continue;
            if (!sdf_tchk_terminal_matches(check, vpiTchkDataTerm, data) ||
                !sdf_tchk_terminal_matches(check, vpiTchkRefTerm, reference))
                  continue;
            matches += 1;
            vpiHandle scope = vpi_handle(vpiScope, check);
            double scale = sdf_delay_scale(scope);
            double scaled_recovery = recovery.value * scale;
            double scaled_removal = removal.value * scale;
            if (!sdf_put_two_event_limits(check, target, scope, recovery, removal,
                                          name, lineno, &reported)) continue;
            if (sdf_flag_inform) {
                  sdf_inform_two_event_check(check, target, scope, check_type == vpiRecrem,
                                             name, reference.port.string_val, data.port.string_val,
                                             check_type == vpiRecovery ? scaled_recovery : scaled_removal,
                                             lineno);
            }
      }
      if (!matches)
            vpi_printf("SDF ERROR: %s:%d: Unable to match %s %s -> %s in %s\n",
                       sdf_fname, lineno, name, reference.port.string_val,
                       data.port.string_val, vpi_get_str(vpiFullName, sdf_cur_cell));
}

static void sdf_recovery_removal_values(int check_type, struct sdf_tchk_port_s reference,
                                  struct sdf_tchk_port_s data,
                                  struct sdf_delay_s recovery,
                                  struct sdf_delay_s removal, int lineno)
{
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_recovery_removal_values_cell(check_type, reference, data, recovery, removal, lineno);
}

static void sdf_recovery_removal_limits(int check_type, struct sdf_tchk_port_s reference,
                           struct sdf_tchk_port_s data,
                           struct sdf_delay_s limit, int lineno)
{
      struct sdf_delay_s omitted = {0, 0.0};
      assert(check_type == vpiRecovery || check_type == vpiRemoval);
      sdf_recovery_removal_values(check_type, reference, data,
                            check_type == vpiRecovery ? limit : omitted,
                            check_type == vpiRemoval ? limit : omitted, lineno);
}

void sdf_recrem_limits(struct sdf_tchk_port_s reference,
                          struct sdf_tchk_port_s data,
                          struct sdf_delay_s recovery,
                          struct sdf_delay_s removal, int lineno)
{
      sdf_recovery_removal_values(vpiRecrem, reference, data, recovery, removal, lineno);
}

/* SDF lists data before reference for SETUP, HOLD and SETUPHOLD.
 * Standard cross-mapping updates standalone checks and the corresponding
 * combined limit slots. An omitted slot retains the existing object value. */
static void sdf_setup_hold_values_cell(int check_type, struct sdf_tchk_port_s data,
                                  struct sdf_tchk_port_s reference,
                                  struct sdf_delay_s setup,
                                  struct sdf_delay_s hold, int lineno)
{
      const char* name = check_type == vpiSetup ? "SETUP" :
                         check_type == vpiHold ? "HOLD" : "SETUPHOLD";
      assert(check_type == vpiSetup || check_type == vpiHold ||
             check_type == vpiSetupHold);
      if (!data.port.string_val || !reference.port.string_val ||
          data.condition.kind == SDF_TCHK_COND_UNSUPPORTED ||
          reference.condition.kind == SDF_TCHK_COND_UNSUPPORTED) {
            vpi_printf("SDF WARNING: %s:%d: conditional or hierarchical %s event not supported.\n",
                       sdf_fname, lineno, name);
            return;
      }
      if (!sdf_cur_cell || !sdf_cur_cell_type_matches ||
          (!setup.defined && !hold.defined)) return;
      if ((setup.defined && !isfinite(setup.value)) ||
          (hold.defined && !isfinite(hold.value))) {
            vpi_printf("SDF ERROR: %s:%d: invalid %s limit\n",
                       sdf_fname, lineno, name);
            return;
      }
      vpiHandle checks = vpi_iterate(vpiTchk, sdf_cur_cell);
      vpiHandle check;
      unsigned matches = 0;
      struct sdf_negative_reports reported = {0};
      while (checks && (check = vpi_scan(checks))) {
            int target = vpi_get(vpiTchkType, check);
            if (target != vpiSetupHold && target != vpiSetup && target != vpiHold)
                  continue;
            if (check_type != vpiSetupHold && target != check_type &&
                target != vpiSetupHold) continue;
            if ((target == vpiSetup && !setup.defined) ||
                (target == vpiHold && !hold.defined)) continue;
            if (!sdf_tchk_terminal_matches(check, vpiTchkDataTerm, data) ||
                !sdf_tchk_terminal_matches(check, vpiTchkRefTerm, reference))
                  continue;
            matches += 1;
            vpiHandle scope = vpi_handle(vpiScope, check);
            double scale = sdf_delay_scale(scope);
            double scaled_setup = setup.value * scale;
            double scaled_hold = hold.value * scale;
            if (!sdf_put_two_event_limits(check, target, scope, setup, hold,
                                          name, lineno, &reported)) continue;
            if (sdf_flag_inform) {
                  sdf_inform_two_event_check(check, target, scope, check_type == vpiSetupHold,
                                             name, data.port.string_val, reference.port.string_val,
                                             check_type == vpiSetup ? scaled_setup : scaled_hold,
                                             lineno);
            }
      }
      if (!matches)
            vpi_printf("SDF ERROR: %s:%d: Unable to match %s %s -> %s in %s\n",
                       sdf_fname, lineno, name, data.port.string_val,
                       reference.port.string_val, vpi_get_str(vpiFullName, sdf_cur_cell));
}

static void sdf_setup_hold_values(int check_type, struct sdf_tchk_port_s data,
                                  struct sdf_tchk_port_s reference,
                                  struct sdf_delay_s setup,
                                  struct sdf_delay_s hold, int lineno)
{
      for (size_t idx = 0; select_record_target(idx); idx += 1)
            sdf_setup_hold_values_cell(check_type, data, reference, setup, hold, lineno);
}

static void sdf_setup_hold_limits(int check_type, struct sdf_tchk_port_s data,
                           struct sdf_tchk_port_s reference,
                           struct sdf_delay_s limit, int lineno)
{
      struct sdf_delay_s omitted = {0, 0.0};
      assert(check_type == vpiSetup || check_type == vpiHold);
      sdf_setup_hold_values(check_type, data, reference,
                            check_type == vpiSetup ? limit : omitted,
                            check_type == vpiHold ? limit : omitted, lineno);
}

void sdf_setuphold_limits(struct sdf_tchk_port_s data,
                          struct sdf_tchk_port_s reference,
                          struct sdf_delay_s setup,
                          struct sdf_delay_s hold, int lineno)
{
      sdf_setup_hold_values(vpiSetupHold, data, reference, setup, hold, lineno);
}

/* SETUP/HOLD SDF records list data before reference. RECOVERY/REMOVAL
 * records list the asynchronous reference before the clock/data event. */
void sdf_two_event_limits(int check_type, struct sdf_tchk_port_s first,
                          struct sdf_tchk_port_s second,
                          struct sdf_delay_s limit, int lineno)
{
      if (check_type == vpiRecovery || check_type == vpiRemoval)
            sdf_recovery_removal_limits(check_type, first, second, limit, lineno);
      else
            sdf_setup_hold_limits(check_type, first, second, limit, lineno);
}

static PLI_INT32 sys_sdf_annotate_calltf(ICARUS_VPI_CONST PLI_BYTE8*name)
{
	/* IEEE 1497: a file with no (TIMESCALE ...) entry defaults to 1ns. Reset
	   here so a second $sdf_annotate cannot inherit the previous file's
	   timescale. */
      sdf_timescale = 1.0e-9;
      sdf_cur_cell_type_matches = 0;

      vpiHandle callh = vpi_handle(vpiSysTfCall, 0);
      vpiHandle argv = vpi_iterate(vpiArgument, callh);
      FILE *sdf_fd;
      char *fname = get_filename(callh, name, vpi_scan(argv));

      if (fname == 0) {
	    vpi_free_object(argv);
	    return 0;
      }

      if (sdf_flag_inform) {
	    vpi_printf("SDF INFO: Loading %s from %s:%d\n",
	               fname,
	               vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
      }

      sdf_fd = fopen(fname, "r");
      if (sdf_fd == 0) {
	    vpi_printf("SDF WARNING: %s:%d: ", vpi_get_str(vpiFile, callh),
	               (int)vpi_get(vpiLineNo, callh));
	    vpi_printf("Unable to open SDF file \"%s\"."
		       " Skipping this annotation.\n", fname);
	    vpi_free_object(argv);
	    free(fname);
	    return 0;
      }
      sdf_fname = fname;

	/* The optional second argument is the scope to annotate. */
      sdf_scope = vpi_scan(argv);
      if (sdf_scope) vpi_free_object(argv);
      else sdf_scope = vpi_handle(vpiScope, callh);

	/* Select which delay to use. */
      sdf_min_typ_max = vpi_get(_vpiDelaySelection, 0);

      sdf_cur_cell = 0;
      sdf_callh = callh;
      memset(&sdf_total, 0, sizeof sdf_total);
      sdf_unsupported_count = 0;
      sdf_repeated_iopath_count = 0;
      sdf_missing_value_count = 0;
      sdf_process_file(sdf_fd, fname);
      sdf_cell_iopaths_clear();
      sdf_apply_pathpulse_percent();
      sdf_children_clear();
      if (sdf_unsupported_count)
	    vpi_printf("SDF WARNING: %s: %u unsupported %s ignored%s.\n", fname,
	               sdf_unsupported_count,
	               sdf_unsupported_count == 1 ? "entry was" : "entries were",
	               sdf_flag_warning ? "" : " (list them with the vvp flag -sdf-warn)");
      if (sdf_missing_value_count)
	    vpi_printf("SDF WARNING: %s: %u %s no %s number and annotated nothing; "
	               "select another one with iverilog -Tmin, -Ttyp or -Tmax%s.\n",
	               fname, sdf_missing_value_count,
	               sdf_missing_value_count == 1 ? "value has" : "values have",
	               sdf_selected_value_name(),
	               sdf_flag_warning ? "" : " (list them with the vvp flag -sdf-warn)");
      if (sdf_repeated_iopath_count)
	    vpi_printf("SDF WARNING: %s: %u IOPATH %s the pins of an earlier entry "
	               "of the same cell and %s it on every path between them%s.\n",
	               fname, sdf_repeated_iopath_count,
	               sdf_repeated_iopath_count == 1 ? "entry repeats" : "entries repeat",
	               sdf_repeated_iopath_count == 1 ? "replaces" : "replace",
	               sdf_flag_warning ? "" : " (list them with the vvp flag -sdf-warn)");
      if (sdf_flag_summary)
	    vpi_printf("SDF SUMMARY: %s: %lu cells, %lu path delays, %lu timing checks and "
	               "%lu wire delays annotated in %s.\n", fname, sdf_total.cells,
	               sdf_total.paths, sdf_total.checks, sdf_total.wires,
	               vpi_get_str(vpiFullName, sdf_scope));
      sdf_callh = 0;
      free(wildcard_cells);
      wildcard_cells = NULL;
      wildcard_capacity = wildcard_count = 0;
      instance_kind = SDF_NO_INSTANCE;

      fclose(sdf_fd);
      sdf_fname = NULL;
      free(fname);
      return 0;
}

void sys_sdf_register(void)
{
      s_vpi_systf_data tf_data;
      vpiHandle res;

      tf_data.type      = vpiSysTask;
      tf_data.tfname    = "$sdf_annotate";
      tf_data.calltf    = sys_sdf_annotate_calltf;
      tf_data.compiletf = sys_sdf_annotate_compiletf;
      tf_data.sizetf    = 0;
      tf_data.user_data = "$sdf_annotate";
      res = vpi_register_systf(&tf_data);
      vpip_make_systf_system_defined(res);
}

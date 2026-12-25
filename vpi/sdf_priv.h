#ifndef IVL_sdf_priv_h
#define IVL_sdf_priv_h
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

# include  <stdio.h>
# include  <stdbool.h>

/*
 * Invoke the parser to parse the opened SDF file. The fd is the SDF
 * file already opened and ready for reading. The path is the path to
 * the file and is only used for error messages.
 */
extern void sdf_process_file(FILE*fd, const char*path);

extern int sdf_flag_warning;
extern int sdf_flag_inform;

extern int sdf_min_typ_max;

/* The timescale given in the SDF file header, expressed in seconds
   (for example 1ps is 1.0e-12). IEEE 1497 makes 1ns the default when the
   header contains no (TIMESCALE ...) entry. */
extern double sdf_timescale;

/* ****
 * These functions are called by the parser to process the SDF file as
 * it is parsed.
 */

struct sdf_delay_s {
      int defined;
      double value;
};

/* One delay value with its optional pulse limits: (delay r-limit e-limit). */
struct sdf_delval_s {
      struct sdf_delay_s delay;
      struct sdf_delay_s reject;
      struct sdf_delay_s error;
      bool limits; /* The limits were written, possibly as empty values. */
};

/* The count can exceed 12 for a malformed list; only 12 entries are kept. */
struct sdf_delval_list_s {
      int count;
      struct sdf_delay_s val[12];
      struct sdf_delay_s reject[12];
      struct sdf_delay_s error[12];
      bool limits[12];
};

/* One end of a module path: a port, or one declared bit of it. */
struct sdf_path_port {
      char*name;
      bool selected;
      int index;
      int edge;
};

struct sdf_path_s {
      struct sdf_path_port src;
      struct sdf_path_port dst;
};

struct port_with_edge_s {
      int vpi_edge;
      char*string_val;
};

/* Timing COND identity is separate from IOPATH condition expressions. */
enum sdf_tchk_cond_kind {
      SDF_TCHK_COND_NONE,
      SDF_TCHK_COND_UNSUPPORTED,
      SDF_TCHK_COND_BARE,
      SDF_TCHK_COND_EQ0,
      SDF_TCHK_COND_EQ1
};

struct sdf_tchk_condition_s {
      enum sdf_tchk_cond_kind kind;
      char*name;
      int logical_not_line;
};

struct sdf_tchk_port_s {
      struct port_with_edge_s port;
      struct sdf_tchk_condition_s condition;
};

struct interconnect_port_s {
      char* name;
      bool has_index;
      unsigned long index; // invalid if has_index is false
};

/* A malformed INSTANCE selects nothing: its CELL is read and not annotated. */
extern void sdf_clear_instance(void);
extern void sdf_select_instance(const char*celltype, const char*inst,
                                const int sdf_lineno);

extern bool sdf_increment;

/* IOPATH, with the key of its COND expression, or for CONDELSE. */
extern void sdf_cond_iopath_delays(const char*key, bool ifnone, struct sdf_path_port src, struct sdf_path_port dst,
                                   const struct sdf_delval_list_s*values, int line);

extern void sdf_interconnect_delays(struct interconnect_port_s port1,
                                    struct interconnect_port_s port2,
                                    const struct sdf_delval_list_s*delval_list,
                                    bool increment,
                                    const int sdf_lineno);

/* PORT: the delay of an input port, from every source that drives it. */
extern void sdf_port_delays(struct interconnect_port_s port,
                            const struct sdf_delval_list_s*delval_list,
                            bool increment, const int sdf_lineno);

/* DEVICE: every module path to the named output, or to all outputs of the
   cell when no port is named. */
extern void sdf_device_delays(const struct sdf_path_port*port,
                              const struct sdf_delval_list_s*delval_list,
                              const int sdf_lineno);

/* PATHPULSE and PATHPULSEPERCENT: the pulse limits of the paths from src to
   dst, or of every path of the cell when no path is named. */
extern void sdf_pathpulse(bool percent, struct sdf_path_s ends,
                          struct sdf_delay_s reject, struct sdf_delay_s error,
                          const int sdf_lineno);

/* Count an entry that is read and skipped because it is not supported. */
extern void sdf_unsupported(const char*what, const int sdf_lineno);

/* Count a (min:typ:max) value that lacks the number selected with -T. */
extern void sdf_missing_value(const int sdf_lineno);

/* check_type is vpiSkew for (SKEW ...), vpiFullskew for (BIDIRECTSKEW ...)
   and vpiNoChange for (NOCHANGE ...). The ports are in SDF order, which is
   the order of the HDL check: reference event, then data event. */
extern void sdf_skew_limits(int check_type, struct sdf_tchk_port_s reference,
			    struct sdf_tchk_port_s data,
			    struct sdf_delay_s first, struct sdf_delay_s second,
			    int lineno);
extern void sdf_width_limits(struct sdf_tchk_port_s reference,
                              struct sdf_delay_s limit, int lineno);
extern void sdf_period_limits(struct sdf_tchk_port_s reference,
                               struct sdf_delay_s limit, int lineno);
extern void sdf_two_event_limits(int check_type,
                                  struct sdf_tchk_port_s first,
                                  struct sdf_tchk_port_s second,
                                  struct sdf_delay_s limit, int lineno);

extern void sdf_recrem_limits(struct sdf_tchk_port_s reference,
                              struct sdf_tchk_port_s data,
                              struct sdf_delay_s recovery,
                              struct sdf_delay_s removal, int lineno);

extern void sdf_setuphold_limits(struct sdf_tchk_port_s data,
                                 struct sdf_tchk_port_s reference,
                                 struct sdf_delay_s setup,
                                 struct sdf_delay_s hold, int lineno);

#endif /* IVL_sdf_priv_h */


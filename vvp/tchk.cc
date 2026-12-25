/*
 * Copyright (c) 2023-2026 Stephen Williams (steve@icarus.com)
 * Copyright (c) 2023 Leo Moser (leo.moser@pm.me)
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

# include "tchk.h"
# include "compile.h"
# include "schedule.h"
# include "vpi_priv.h"
# include "vvp_net_sig.h"
# include <algorithm>
# include <cmath>
# include <cstring>
# include <fstream>
# include <map>
# include <string>
# include <tuple>
# include <unordered_map>
# include <unordered_set>
# include <sys/stat.h>

bool vpip_tchk_delay_to_ticks(double value, const __vpiScope* scope,
                               vvp_time64_t& ticks)
{
      if (!scope || !std::isfinite(value) || value < 0) return false;
      int local_shift = scope->time_units - scope->time_precision;
      int global_shift = scope->time_precision - vpip_get_time_precision();
      if (local_shift < 0 || global_shift < 0) return false;
      double scaled = value * pow(10.0, local_shift);
      if (!std::isfinite(scaled)) return false;
      // Match the ordinary module-delay rounding before checking overflow.
      double rounded = floor(scaled + 0.5);
      long double total = (long double) rounded * powl(10.0L, global_shift);
      if (!std::isfinite(total) ||
          total >= ldexpl(1.0L, 64))
            return false;
      ticks = vpip_scaled_real_to_time64(value, scope);
      return true;
}

// Sample the current scalar directly at a physical reference delivery. A
// separately cached condition input would depend on fanout delivery order when
// the condition aliases the reference, and condition changes are not events.
static bool timing_condition_satisfied(vpiHandle condition, unsigned code)
{
      if (!condition) return true;
      s_vpi_value value;
      value.format = vpiScalarVal;
      vpi_get_value(condition, &value);
      // Codes 2 and 3 also admit X/Z. Against a known bit, case inequality
      // is true for X/Z, and a logical comparison yields X and qualifies.
      if (code >= 2 && (value.value.scalar == vpiX || value.value.scalar == vpiZ))
            return true;
      return value.value.scalar == ((code & 1) ? vpi1 : vpi0);
}

vvp_fun_tchk_width::vvp_fun_tchk_width(int start_edge,
                                      vvp_time64_t limit,
                                      vvp_time64_t threshold,
                                      unsigned condition_code)
: vpi_tchk(nullptr), previous_(BIT4_X), condition_code_(condition_code),
  start_edge_(start_edge),
  close_edge_(start_edge == 1 ? -1 : 1),
  limit_(limit), threshold_(threshold), opening_time_(0), have_opening_(false)
{
      assert(start_edge == 1 || start_edge == -1);
}

void vvp_fun_tchk_width::recv_vec4(vvp_net_ptr_t port,
                                  const vvp_vector4_t& value, vvp_context_t)
{
      assert(port.port() == 0 && value.size() == 1);
      int transition = edge(previous_, value.value(0));
      previous_ = value.value(0);
      if (!timing_condition_satisfied(vpi_tchk->condition_, condition_code_))
            return;
      if (transition == start_edge_) {
            opening_time_ = schedule_simtime();
            have_opening_ = true;
      } else if ((transition == close_edge_) && have_opening_) {
            vvp_time64_t now = schedule_simtime();
            vvp_time64_t width = now - opening_time_;
            if (threshold_ < width && width < limit_)
                  violation(now, width);
      }
}

/* Run-time switches, given as plusargs on the vvp command line:
 *   +notimingchecks        no timing check is evaluated or reported
 *   +no_notifier           violations are reported, notifiers do not toggle
 *   +tchk_off=<scope>      no violations from this scope and those below it
 *   +tchk_off_file=<file>  one such scope per line; # starts a comment
 * Delays on delayed timing-check terminals are kept in every case, so the
 * functional behaviour does not depend on these switches. */
namespace {
struct tchk_options_t {
      bool parsed = false;
      bool all_off = false;
      bool no_notifier = false;
      std::vector<std::string> off_scopes;
};
tchk_options_t tchk_options;

/* Take one hierarchical name from TEXT. An escaped name inside it is written
 * as in Verilog, from a backslash to the next blank, or without the two. */
void tchk_add_off_scope(const std::string&text)
{
      static const char blanks[] = " \t\r\n";
      size_t cur = text.find_first_not_of(blanks);
      std::string name;
      while (cur < text.size() && !strchr(blanks, text[cur])) {
            if (text[cur] == '\\' && (name.empty() || name.back() == '.')) {
                  size_t end = text.find_first_of(blanks, cur);
                  if (end == std::string::npos) end = text.size();
                  name.append(text, cur + 1, end - cur - 1);
                  cur = end < text.size() ? end + 1 : end;
                  // Only another level of the hierarchy continues the name.
                  if (cur < text.size() && text[cur] != '.') break;
            } else {
                  name += text[cur++];
            }
      }
      if (!name.empty()) tchk_options.off_scopes.push_back(name);
}

// One name per line. A comment starts with # at the start of a line or after
// a blank, since an escaped name may have one inside.
bool tchk_read_off_file(const char*path)
{
      // Some systems open a directory and read it as an empty file.
      struct stat info;
      if (stat(path, &info) != 0 || (info.st_mode & S_IFMT) == S_IFDIR) return false;
      std::ifstream file(path);
      std::string line;
      bool first = true;
      while (std::getline(file, line)) {
            if (first && line.compare(0, 3, "\xef\xbb\xbf") == 0) line.erase(0, 3);
            first = false;
            for (size_t idx = 0; idx < line.size(); idx += 1)
                  if (line[idx] == '#' &&
                      (idx == 0 || line[idx-1] == ' ' || line[idx-1] == '\t'))
                        line.erase(idx);
            tchk_add_off_scope(line);
      }
      return file.eof() && !file.bad();
}

// Remove the names that some scope of the design has.
void tchk_find_off_scopes(const std::vector<vpiHandle>&items,
                          std::unordered_set<std::string>&names)
{
      for (vpiHandle item : items) {
            __vpiScope*scope = dynamic_cast<__vpiScope*>(item);
            if (!scope) continue;
            names.erase(vpi_get_str(vpiFullName, scope));
            if (!names.empty()) tchk_find_off_scopes(scope->intern, names);
            if (names.empty()) return;
      }
}

void tchk_parse_options()
{
      tchk_options.parsed = true;
      s_vpi_vlog_info info;
      if (!vpi_get_vlog_info(&info)) return;
      for (int idx = 0; idx < info.argc; idx += 1) {
            const char*arg = info.argv[idx];
            if (strcmp(arg, "+notimingchecks") == 0 ||
                strcmp(arg, "+notimingcheck") == 0) {
                  tchk_options.all_off = true;
            } else if (strcmp(arg, "+no_notifier") == 0) {
                  tchk_options.no_notifier = true;
            } else if (strncmp(arg, "+tchk_off=", 10) == 0) {
                  tchk_add_off_scope(arg + 10);
            } else if (strncmp(arg, "+tchk_off_file=", 15) == 0) {
                  if (!tchk_read_off_file(arg + 15))
                        vpi_printf("Timing check warning: cannot read %s\n", arg + 15);
            }
      }
      if (tchk_options.off_scopes.empty()) return;
      std::unordered_set<std::string> unknown(tchk_options.off_scopes.begin(),
                                              tchk_options.off_scopes.end());
      __vpiHandle**roots;
      unsigned root_count;
      vpip_make_root_iterator(roots, root_count);
      tchk_find_off_scopes(std::vector<vpiHandle>(roots, roots + root_count), unknown);
      for (const std::string&name : tchk_options.off_scopes)
            if (unknown.erase(name))
                  vpi_printf("Timing check warning: +tchk_off scope %s "
                             "is not in the design.\n", name.c_str());
}
}

bool vpip_tchk_all_off()
{
      if (!tchk_options.parsed) tchk_parse_options();
      return tchk_options.all_off;
}

bool vpip_tchk_scope_enabled(__vpiScope* scope)
{
      if (vpip_tchk_all_off()) return false;
      if (tchk_options.off_scopes.empty()) return true;
      const std::string name = vpi_get_str(vpiFullName, scope);
      for (const std::string&off : tchk_options.off_scopes) {
            if (name.compare(0, off.size(), off) != 0) continue;
            if (name.size() == off.size() || name[off.size()] == '.') return false;
      }
      return true;
}

bool vvp_tchk_group::reported(vvp_time64_t time)
{
      for (vvp_time64_t cur : times_) if (cur == time) return true;
      times_.push_back(time);
      if (times_.size() > 16) times_.pop_front();
      return false;
}

static bool tchk_group_reported(vvp_tchk_group*group, vvp_time64_t time)
{
      return group && group->reported(time);
}

/* Toggle after the active events of this time step. The check and the
 * cell's state element see the same edge in an arbitrary order; a notifier
 * that changed first would be overwritten by the ordinary response to that
 * edge. */
static void toggle_notifier(__vpiSignal*notifier)
{
      vvp_signal_value* signal =
            dynamic_cast<vvp_signal_value*>(notifier->node->fil);
      assert(signal);
      vvp_vector4_t old;
      signal->vec4_value(old);
      assert(old.size() == 1);
      if (old.value(0) == BIT4_Z) return;
      // Several violations in one time step still toggle once each, so
      // continue from a toggle that is already queued.
      struct queued_toggle { vvp_time64_t time; vvp_bit4_t value; };
      static std::unordered_map<vvp_net_t*, queued_toggle> queued;
      vvp_time64_t now = schedule_simtime();
      vvp_bit4_t from = old.value(0);
      auto found = queued.find(notifier->node);
      if (found != queued.end() && found->second.time == now)
            from = found->second.value;
      vvp_bit4_t next = from == BIT4_1 ? BIT4_0 : BIT4_1;
      queued[notifier->node] = queued_toggle{now, next};
      schedule_assign_vector(vvp_net_ptr_t(notifier->node, 0), 0, 0,
                             vvp_vector4_t(1, next), 0);
}

namespace {
struct tchk_toggle_event : public vvp_gen_event_s {
      explicit tchk_toggle_event(__vpiSignal*n) : notifier(n) { }
      void run_run() override { toggle_notifier(notifier); }
      __vpiSignal*notifier;
};
}

/* Timing checks deliver the declared notifier and actual timing callback.
 * Retain #999's notifier convention without making a notifier mandatory. */
static void notify_timing_violation(vpiHandle check, vpiHandle notifier_handle,
                                    vvp_time64_t delay = 0)
{
      if (notifier_handle && !tchk_options.no_notifier) {
            __vpiSignal* notifier = dynamic_cast<__vpiSignal*>(notifier_handle);
            assert(notifier);
            if (delay == 0) toggle_notifier(notifier);
            else schedule_generic(new tchk_toggle_event(notifier), delay,
                                  false, false, true);
      }
      vpip_tchk_violation(check);
}

/* The checks other than $setuphold and $recrem measure the terminals
 * themselves. If the negative-limit solver delays such a terminal, a cell
 * that uses the delayed net responds to the event later, and would replace
 * the X of a notifier that toggled at once. Return the time until the last
 * of the events of a violation has passed: one that happens now and,
 * optionally, one of the given earlier time. */
static vvp_time64_t tchk_notifier_delay(const vvp_fun_tchk_delay*closing,
                                        const vvp_fun_tchk_delay*opening,
                                        vvp_time64_t opening_time)
{
      vvp_time64_t delay = closing ? closing->shift : 0;
      if (opening && opening->shift) {
            vvp_time64_t now = schedule_simtime();
            vvp_time64_t arrival = opening_time + opening->shift;
            if (arrival > now + delay) delay = arrival - now;
      }
      return delay;
}

void vvp_fun_tchk_width::violation(vvp_time64_t now, vvp_time64_t width)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group, now)) return;
      vpi_printf("Timing violation: $width at %g (module units), "
                 "width=%g limit=%g threshold=%g, %s:%u, scope=%s\n",
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(width, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 vpip_time_to_scaled_real(threshold_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));

      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_,
                              tchk_notifier_delay(stream, nullptr, 0));
}

vvp_fun_tchk_period::vvp_fun_tchk_period(int reference_edge, vvp_time64_t limit,
                                        unsigned condition_code)
: vpi_tchk(nullptr), previous_(BIT4_X), condition_code_(condition_code),
  reference_edge_(reference_edge),
  limit_(limit), reference_time_(0), have_reference_(false)
{
      assert(reference_edge == 1 || reference_edge == -1);
}

void vvp_fun_tchk_period::recv_vec4(vvp_net_ptr_t port,
                                   const vvp_vector4_t& value, vvp_context_t)
{
      assert(port.port() == 0 && value.size() == 1);
      int transition = edge(previous_, value.value(0));
      previous_ = value.value(0);
      if (transition != reference_edge_ ||
          !timing_condition_satisfied(vpi_tchk->condition_, condition_code_))
            return;

      vvp_time64_t now = schedule_simtime();
      if (have_reference_) {
            vvp_time64_t period = now - reference_time_;
            if (period < limit_) violation(now, period);
      }
      reference_time_ = now;
      have_reference_ = true;
}

void vvp_fun_tchk_period::violation(vvp_time64_t now, vvp_time64_t period)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group, now)) return;
      vpi_printf("Timing violation: $period at %g (module units), "
                 "period=%g limit=%g, %s:%u, scope=%s\n",
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(period, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_,
                              tchk_notifier_delay(stream, nullptr, 0));
}


vvp_fun_tchk_two_event::vvp_fun_tchk_two_event(int kind, int reference_edge,
                                              int data_edge,
                                              vvp_time64_t limit,
                                              unsigned reference_condition_value,
                                              unsigned data_condition_value)
: vpi_tchk(nullptr), kind_(kind), previous_{BIT4_X, BIT4_X},
  condition_values_{reference_condition_value, data_condition_value},
  reference_edge_(reference_edge), data_edge_(data_edge), limit_(limit),
  timestamp_(0), earlier_timestamp_(0), have_timestamp_(false), have_earlier_(false)
{
      assert(kind == vpiSetup || kind == vpiHold ||
             kind == vpiRecovery || kind == vpiRemoval);
      assert(reference_edge >= -1 && reference_edge <= 1);
      assert(data_edge >= -1 && data_edge <= 1);
      assert(reference_condition_value <= 1 && data_condition_value <= 1);
}

// Qualifiers do not have event inputs. Read the scalar at the physical event,
// avoiding a separately cached condition whose value would depend on fanout
// order when the qualifier aliases a terminal.
static bool two_event_condition_satisfied(vpiHandle condition, unsigned wanted)
{
      if (!condition) return true;
      s_vpi_value value;
      value.format = vpiScalarVal;
      vpi_get_value(condition, &value);
      return value.value.scalar == (wanted ? vpi1 : vpi0);
}

const char* vvp_fun_tchk_two_event::name() const
{
      switch (kind_) {
          case vpiSetup: return "setup";
          case vpiHold: return "hold";
          case vpiRecovery: return "recovery";
          case vpiRemoval: return "removal";
          default: assert(0); return "unknown";
      }
}

static bool tchk_event_matches(int selected_edge, vvp_bit4_t before,
                               vvp_bit4_t after)
{
      if (before == after) return false;
      return selected_edge == 0 || edge(before, after) == selected_edge;
}

void vvp_fun_tchk_two_event::recv_vec4(vvp_net_ptr_t port,
                                       const vvp_vector4_t& value,
                                       vvp_context_t)
{
      assert(port.port() < 2 && value.size() == 1 && vpi_tchk);
      unsigned index = port.port();
      vvp_bit4_t next = value.value(0);
      __vpiSignal* reference = dynamic_cast<__vpiSignal*>(vpi_tchk->reference_);
      __vpiSignal* data = dynamic_cast<__vpiSignal*>(vpi_tchk->data_);
      assert(reference && data);

      // If both terminals name the same signal, one physical delivery supplies
      // both roles. Do not let the duplicate fanout callbacks choose their order.
      if (reference->node == data->node) {
            if (index != 0) return;
            bool ref_event = tchk_event_matches(reference_edge_, previous_[0], next);
            bool data_event = tchk_event_matches(data_edge_, previous_[0], next);
            previous_[0] = previous_[1] = next;
            // Sample both roles before a comparison can change a notifier.
            ref_event = ref_event && two_event_condition_satisfied(
                  vpi_tchk->reference_condition_, condition_values_[0]);
            data_event = data_event && two_event_condition_satisfied(
                  vpi_tchk->data_condition_, condition_values_[1]);
            process_events(ref_event, data_event);
            return;
      }

      int selected_edge = index == 0 ? reference_edge_ : data_edge_;
      bool matched = tchk_event_matches(selected_edge, previous_[index], next);
      previous_[index] = next;
      vpiHandle condition = index == 0 ? vpi_tchk->reference_condition_
                                      : vpi_tchk->data_condition_;
      matched = matched && two_event_condition_satisfied(condition,
                                                         condition_values_[index]);
      if (matched) process_events(index == 0, index == 1);
}

void vvp_fun_tchk_two_event::process_events(bool reference_event, bool data_event)
{
      // SETUP and REMOVAL timestamp data, then check reference. HOLD and
      // RECOVERY timestamp reference, then check data. RR reference is the
      // asynchronous control; data is the clock, matching the HDL/VPI roles.
      bool timestamp_data = kind_ == vpiSetup || kind_ == vpiRemoval;
      bool timestamp_event = timestamp_data ? data_event : reference_event;
      bool timecheck_event = timestamp_data ? reference_event : data_event;
      vvp_time64_t now = schedule_simtime();
      if (timestamp_event) {
            if (have_timestamp_ && timestamp_ != now) {
                  earlier_timestamp_ = timestamp_;
                  have_earlier_ = true;
            }
            timestamp_ = now;
            have_timestamp_ = true;
      }
      if (!timecheck_event || !have_timestamp_) return;

      vvp_time64_t interval = now - timestamp_;
      // SETUP/REMOVAL exclude zero; HOLD/RECOVERY include it. Upper equality
      // is safe for all four. Missing history is distinct from a real t=0 event.
      bool include_zero = kind_ == vpiHold || kind_ == vpiRecovery;
      // An event of this same time does not hide the one before it.
      if (interval == 0 && !include_zero && have_earlier_)
            interval = now - earlier_timestamp_;
      if ((include_zero || interval != 0) && interval < limit_)
            violation(now, interval);
}

void vvp_fun_tchk_two_event::violation(vvp_time64_t now, vvp_time64_t interval)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group, now)) return;
      vpi_printf("Timing violation: $%s at %g (module units), "
                 "interval=%g limit=%g, %s:%u, scope=%s\n",
                 name(),
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(interval, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));
      const unsigned closing = kind_ == vpiSetup || kind_ == vpiRemoval ? 0 : 1;
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_,
                              tchk_notifier_delay(stream[closing], stream[1-closing],
                                                  now - interval));
}


namespace {
// A timer of a skew check, or the report at the end of a time step.
struct tchk_skew_event : public vvp_gen_event_s {
      tchk_skew_event(vvp_fun_tchk_skew*f, bool t, unsigned s)
      : fun(f), timer(t), serial(s) { }
      void run_run() override { fun->end_of_step(timer, serial); }
      vvp_fun_tchk_skew*fun;
      bool timer;
      unsigned serial;
};
}

vvp_fun_tchk_skew::vvp_fun_tchk_skew(kind_t kind, int reference_edge, int data_edge,
                                     int64_t limit, int64_t limit2,
                                     bool event_based, bool remain_active,
                                     unsigned reference_condition_value,
                                     unsigned data_condition_value)
: vpi_tchk(nullptr), kind_(kind), previous_{BIT4_X, BIT4_X},
  condition_values_{reference_condition_value, data_condition_value},
  reference_edge_(reference_edge), data_edge_(data_edge), limit_{limit, limit2},
  event_based_(event_based), remain_active_(remain_active),
  waiting_(0), wait_time_(0), timer_serial_(0),
  pending_(false), pending_terminal_(0), pending_time_(0), pending_interval_(0),
  pending_limit_(0),
  level_active_(false), have_trail_(false), have_candidate_(false),
  lead_time_(0), trail_time_(0), candidate_time_(0),
  have_data_(false), have_reference_(false),
  last_data_time_(0), last_reference_time_(0), leader_(this)
{
      assert(reference_edge >= -1 && reference_edge <= 1);
      assert(data_edge >= -1 && data_edge <= 1);
      assert(kind != NOCHANGE || reference_edge != 0);
      // $skew is the event based check that is never dormant.
      if (kind == SKEW) event_based_ = remain_active_ = true;
}

const char* vvp_fun_tchk_skew::name() const
{
      static const char*const names[] = {"skew", "timeskew", "fullskew", "nochange"};
      return names[kind_];
}

/* The checks of one vector declaration that have the same limits keep their
 * state in the first of them. Limits annotated for single bits separate
 * those bits. $nochange looks at every bit on its own. */
vvp_fun_tchk_skew* vvp_fun_tchk_skew::leader()
{
      if (group && group->skews_changed) {
            for (auto*cur : group->skews)
                  for (auto*first : group->skews)
                        if (cur == first ||
                            (first->limit_[0] == cur->limit_[0] &&
                             first->limit_[1] == cur->limit_[1])) {
                              cur->leader_ = first;
                              break;
                        }
            group->skews_changed = false;
      }
      return leader_;
}

/* The bits of a vector that change in one time step are one transition. */
bool vvp_fun_tchk_skew::same_transition(bool&have, vvp_time64_t&last) const
{
      vvp_time64_t now = schedule_simtime();
      bool same = group && have && last == now;
      have = true;
      last = now;
      return same;
}

void vvp_fun_tchk_skew::recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                                  vvp_context_t)
{
      assert(port.port() < 2 && value.size() == 1 && vpi_tchk);
      unsigned index = port.port();
      vvp_bit4_t before = previous_[index];
      vvp_bit4_t next = value.value(0);
      previous_[index] = next;
      if (before == next || vpip_tchk_all_off()) return;

      if (index == 0) {
            if (kind_ == NOCHANGE) {
                  nochange_reference(before, next);
            } else if (tchk_event_matches(reference_edge_, before, next)) {
                  leader()->reference_event(two_event_condition_satisfied(
                        vpi_tchk->reference_condition_, condition_values_[0]));
            }
            return;
      }
      if (!tchk_event_matches(data_edge_, before, next) ||
          !two_event_condition_satisfied(vpi_tchk->data_condition_,
                                         condition_values_[1])) return;
      if (kind_ == NOCHANGE) nochange_data();
      else leader()->data_event();
}

void vvp_fun_tchk_skew::start_wait(int waiting)
{
      waiting_ = waiting;
      wait_time_ = schedule_simtime();
      timer_serial_ += 1;
      if (!event_based_)
            schedule_generic(new tchk_skew_event(this, true, timer_serial_),
                             (vvp_time64_t)limit_[waiting - 1], true, false, true);
}

void vvp_fun_tchk_skew::stop_wait()
{
      waiting_ = 0;
      timer_serial_ += 1;
}

void vvp_fun_tchk_skew::defer_violation(unsigned terminal, vvp_time64_t interval,
                                        int64_t limit)
{
      vvp_time64_t now = schedule_simtime();
      if (pending_ && pending_time_ == now) return;
      pending_ = true;
      pending_terminal_ = terminal;
      pending_time_ = now;
      pending_interval_ = interval;
      pending_limit_ = limit;
      schedule_generic(new tchk_skew_event(this, false, 0), 0, true, false, true);
}

void vvp_fun_tchk_skew::reference_event(bool condition)
{
      if (same_transition(have_reference_, last_reference_time_)) return;
      vvp_time64_t now = schedule_simtime();
      // A data event of this time step is simultaneous, not late.
      if (pending_ && pending_time_ == now && pending_terminal_ == 1)
            pending_ = false;
      if (!condition) {
            if (!remain_active_) stop_wait();
            return;
      }
      if (kind_ == FULLSKEW && waiting_ == 2) {
            vvp_time64_t interval = now - wait_time_;
            if (event_based_ && interval > (vvp_time64_t)limit_[1]) {
                  defer_violation(0, interval, limit_[1]);
                  start_wait(1);
            } else {
                  stop_wait();
            }
            return;
      }
      if (kind_ == TIMESKEW && !event_based_ && have_data_ && last_data_time_ == now) {
            // The data event that this wait is for came first.
            stop_wait();
            return;
      }
      start_wait(1);
}

void vvp_fun_tchk_skew::data_event()
{
      if (same_transition(have_data_, last_data_time_)) return;
      vvp_time64_t now = schedule_simtime();
      if (pending_ && pending_time_ == now && pending_terminal_ == 0)
            pending_ = false;
      if (waiting_ != 1) {
            if (kind_ == FULLSKEW) start_wait(2);
            return;
      }
      // Without the event based flag a wait that is still open is in time:
      // the timer closes it when the limit runs out.
      vvp_time64_t interval = now - wait_time_;
      bool late = event_based_ && interval > (vvp_time64_t)limit_[0];
      if (late) defer_violation(1, interval, limit_[0]);
      if (kind_ == FULLSKEW) {
            if (late) start_wait(2);
            else stop_wait();
      } else if (!event_based_ || (late && !remain_active_)) {
            stop_wait();
      }
}

void vvp_fun_tchk_skew::nochange_reference(vvp_bit4_t before, vvp_bit4_t after)
{
      vvp_time64_t now = schedule_simtime();
      int transition = edge(before, after);
      if (transition == reference_edge_) {
            if (!two_event_condition_satisfied(vpi_tchk->reference_condition_,
                                               condition_values_[0])) return;
            level_active_ = true;
            lead_time_ = now;
            have_candidate_ = false;
            // A data event inside the start offset before this edge.
            if (limit_[0] > 0 && have_data_ &&
                now - last_data_time_ < (vvp_time64_t)limit_[0])
                  violation(now, now - last_data_time_, limit_[0]);
      } else if (transition == -reference_edge_ && level_active_) {
            level_active_ = false;
            trail_time_ = now;
            have_trail_ = true;
            // The window ends at this edge when the end offset is zero.
            if (pending_ && pending_time_ == now && limit_[1] == 0)
                  pending_ = false;
            // With a negative end offset the window closed that long ago.
            if (have_candidate_ &&
                now - candidate_time_ > (vvp_time64_t)(-limit_[1]))
                  violation(now, now - candidate_time_, limit_[1]);
            have_candidate_ = false;
      }
}

void vvp_fun_tchk_skew::nochange_data()
{
      vvp_time64_t now = schedule_simtime();
      if (level_active_) {
            // The window opens the start offset before the leading edge, or
            // that long after it when the offset is negative.
            bool open = limit_[0] > 0
                     || (limit_[0] == 0 && now != lead_time_)
                     || (limit_[0] < 0 && now - lead_time_ > (vvp_time64_t)(-limit_[0]));
            if (open && limit_[1] >= 0) {
                  defer_violation(1, now - lead_time_, limit_[1]);
            } else if (open && !have_candidate_) {
                  // Whether this is inside the window is known at the
                  // trailing edge.
                  have_candidate_ = true;
                  candidate_time_ = now;
            }
      } else if (have_trail_ && limit_[1] > 0 &&
                 now - trail_time_ < (vvp_time64_t)limit_[1]) {
            violation(now, now - trail_time_, limit_[1]);
      }
      last_data_time_ = now;
      have_data_ = true;
}

void vvp_fun_tchk_skew::end_of_step(bool timer, unsigned serial)
{
      vvp_time64_t now = schedule_simtime();
      if (timer) {
            if (serial != timer_serial_ || waiting_ == 0) return;
            int waiting = waiting_;
            stop_wait();
            violation(now, now - wait_time_, limit_[waiting - 1]);
            return;
      }
      if (!pending_ || pending_time_ != now) return;
      pending_ = false;
      violation(now, pending_interval_, pending_limit_);
}

void vvp_fun_tchk_delay::recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                                   vvp_context_t context)
{
      if (vvp_fun_tchk_window::pending) vvp_fun_tchk_window::resolve_pending();
      if (!active) {
            port.ptr()->send_vec4(value, context);
            return;
      }
      // Copy the value now. Do not reread the source when the event fires.
      // If the shift was reduced by a later annotation, keep the stream in
      // order behind what is already in flight.
      vvp_time64_t now = schedule_simtime();
      vvp_time64_t arrival = now + shift;
      if (arrival < last_arrival_) arrival = last_arrival_;
      last_arrival_ = arrival;
      while (!transit_.empty() && transit_.front().arrival < now) transit_.pop_front();
      transit_.push_back(transit_t{arrival, now});
      schedule_propagate_vector(port.ptr(), arrival - now, value);
}

vvp_time64_t vvp_fun_tchk_delay::source_time() const
{
      vvp_time64_t now = schedule_simtime(), result = now;
      for (const transit_t&cur : transit_) {
            if (cur.arrival > now) break;
            result = cur.source;
      }
      return result;
}

bool vvp_fun_tchk_window::pending = false;
static std::vector<vvp_fun_tchk_window*> dirty_windows;

vvp_fun_tchk_window::vvp_fun_tchk_window(bool recrem, int reference_edge,
                                         int data_edge, int64_t first_limit,
                                         int64_t second_limit,
                                         unsigned reference_condition_value,
                                         unsigned data_condition_value)
: stream{nullptr, nullptr}, stamp_condition_values{1, 1}, vpi{},
  recrem_(recrem), previous_{BIT4_X, BIT4_X},
  reference_edge_(reference_edge), data_edge_(data_edge),
  condition_values_{reference_condition_value, data_condition_value},
  limit_{first_limit, second_limit}, applied_{first_limit, second_limit},
  tied_(false), queued_(true), enabled_(-1)
{
      assert(reference_edge >= -1 && reference_edge <= 1);
      assert(data_edge >= -1 && data_edge <= 1);
      assert(reference_condition_value <= 1 && data_condition_value <= 1);
      dirty_windows.push_back(this);
      pending = true;
}

void vvp_fun_tchk_window::set_limits(int64_t first, int64_t second)
{
      limit_[0] = first;
      limit_[1] = second;
      if (!queued_) {
            queued_ = true;
            dirty_windows.push_back(this);
      }
      pending = true;
}

static double tchk_signed_scaled_real(int64_t ticks, __vpiScope* scope)
{
      if (ticks < 0)
            return -vpip_time_to_scaled_real((vvp_time64_t)(-ticks), scope);
      return vpip_time_to_scaled_real((vvp_time64_t)ticks, scope);
}

/* The range of d_data - d_ref that this check allows. A limit keeps one tick
 * of margin, so that data which just meets it does not arrive in the same
 * time step as the reference. With a limit of zero the terminals may stay
 * aligned: the cell then sees simultaneous events as it does undelayed.
 * Return false if the check does not constrain the delays. */
bool vvp_fun_tchk_window::delay_range(int64_t&lo, int64_t&hi) const
{
      const int64_t x = x_limit(), y = y_limit();
      lo = y ? 1 - y : 0;
      hi = x ? x - 1 : 0;
      return x || y || tied_;
}

/* Longest-path relaxation of the difference constraints lo <= d_data - d_ref
 * <= hi of the checks, starting from zero delay on every terminal. This
 * yields the smallest nonnegative delays, or fails when a cycle of
 * constraints cannot be met. */
bool vvp_fun_tchk_window::relax(const std::vector<vvp_fun_tchk_window*>&windows,
                                const std::vector<vvp_fun_tchk_delay*>&streams)
{
      for (auto*cur : streams) cur->trial = 0;
      for (size_t round = 0; round < streams.size() + 2; round += 1) {
            bool changed = false;
            for (auto*win : windows) {
                  int64_t lo, hi;
                  if (!win->delay_range(lo, hi)) continue;
                  if (lo > hi) return false;
                  int64_t&d_ref = win->stream[0]->trial;
                  int64_t&d_data = win->stream[1]->trial;
                  if (win->stream[0] == win->stream[1]) {
                        if (lo > 0 || hi < 0) return false;
                        continue;
                  }
                  if (d_data - d_ref < lo) { d_data = d_ref + lo; changed = true; }
                  if (d_data - d_ref > hi) { d_ref = d_data - hi; changed = true; }
                  if (d_ref > max_limit || d_data > max_limit) return false;
            }
            if (!changed) return true;
      }
      return false;
}

void vvp_fun_tchk_window::solve(const std::vector<vvp_fun_tchk_window*>&windows,
                                const std::vector<vvp_fun_tchk_delay*>&streams)
{
      // IEEE 1364-2005 15.5.1: when the delays cannot be resolved, negative
      // limits are set to zero until they can.
      struct zeroed_t { vvp_fun_tchk_window*win; unsigned slot; };
      std::vector<zeroed_t> zeroed;
      typedef std::vector<vvp_fun_tchk_window*> windows_t;
      auto zero_smallest = [&zeroed](const windows_t&from) {
            zeroed_t worst{nullptr, 0};
            for (auto*win : from)
                  for (unsigned idx = 0; idx < 2; idx += 1)
                        if (win->applied_[idx] < 0 &&
                            (!worst.win || win->applied_[idx] <
                                           worst.win->applied_[worst.slot]))
                              worst = zeroed_t{win, idx};
            if (!worst.win) return false;
            worst.win->applied_[worst.slot] = 0;
            zeroed.push_back(worst);
            return true;
      };

      // First the checks that no delay can meet, so that they do not cost
      // other checks their limits.
      for (auto*win : windows) {
            win->applied_[0] = win->limit_[0];
            win->applied_[1] = win->limit_[1];
            win->tied_ = false;
            int64_t lo, hi;
            while (win->delay_range(lo, hi) &&
                   (lo > hi || (win->stream[0] == win->stream[1] && (lo > 0 || hi < 0))))
                  if (!zero_smallest({win})) break;
      }
      auto settle = [&](const windows_t&from, const std::vector<vvp_fun_tchk_delay*>&ends) {
            const size_t start = zeroed.size();
            while (!relax(from, ends))
                  if (!zero_smallest(from)) break;
            // The smallest limit need not be part of the conflict. Give back
            // those that were not.
            for (size_t idx = start; idx < zeroed.size(); ) {
                  const zeroed_t cur = zeroed[idx];
                  cur.win->applied_[cur.slot] = cur.win->limit_[cur.slot];
                  if (relax(from, ends)) {
                        zeroed.erase(zeroed.begin() + idx);
                  } else {
                        cur.win->applied_[cur.slot] = 0;
                        idx += 1;
                  }
            }
      };
      // Then the checks between the same two terminals, which conflict or not
      // whatever the others are. This is all there is to do for the bits of a
      // bus with one clock, and it keeps the cost linear for them.
      std::map<std::pair<vvp_fun_tchk_delay*, vvp_fun_tchk_delay*>, windows_t> pairs;
      for (auto*win : windows)
            pairs[std::minmax(win->stream[0], win->stream[1])].push_back(win);
      for (auto*win : windows) {
            // In the order of the checks, not of the addresses in the map.
            const windows_t&same = pairs[std::minmax(win->stream[0], win->stream[1])];
            if (same.front() == win && same.size() > 1 &&
                win->stream[0] != win->stream[1])
                  settle(same, {win->stream[0], win->stream[1]});
      }
      settle(windows, streams);

      // A check with two zero limits never reports. It still says that data
      // changed after the reference is not sampled and data changed before
      // it is, so keep its terminals aligned where the other checks allow it.
      std::vector<vvp_fun_tchk_window*> ties;
      for (auto*win : windows)
            if (!win->applied_[0] && !win->applied_[1] && win->stream[0] != win->stream[1])
                  ties.push_back(win);
      for (auto*win : ties) win->tied_ = true;
      if (!relax(windows, streams)) {
            for (auto*win : ties) win->tied_ = false;
            for (auto*win : ties) {
                  win->tied_ = true;
                  if (!relax(windows, streams)) win->tied_ = false;
            }
            relax(windows, streams);
      }

      static const char*const names[2][2] = {{"setup", "hold"},
                                            {"recovery", "removal"}};
      // The bits of one check have a warning together.
      typedef std::tuple<vvp_tchk_group*, unsigned, int64_t> warning_t;
      std::map<warning_t, unsigned> bits;
      auto warning = [](const zeroed_t&cur) {
            return warning_t(cur.win->group, cur.slot, cur.win->limit_[cur.slot]);
      };
      for (const zeroed_t&cur : zeroed) bits[warning(cur)] += 1;
      for (const zeroed_t&cur : zeroed) {
            unsigned count = 1;
            if (cur.win->group) {
                  unsigned&left = bits[warning(cur)];
                  count = left;
                  left = 0;
                  if (count == 0) continue;
            }
            vpi_printf("Timing check warning: negative %s limit %g of %s cannot be "
                       "met together with the other limits on its terminals; "
                       "using zero, %s:%u, scope=%s",
                       names[cur.win->recrem_][cur.slot],
                       tchk_signed_scaled_real(cur.win->limit_[cur.slot],
                                               cur.win->vpi.scope),
                       cur.win->recrem_ ? "$recrem" : "$setuphold",
                       file_names[cur.win->vpi.file_idx], cur.win->vpi.lineno,
                       vpi_get_str(vpiFullName, cur.win->vpi.scope));
            if (count > 1) vpi_printf(" (%u bits)", count);
            vpi_printf("\n");
      }
      for (auto*cur : streams) {
            cur->shift = (vvp_time64_t)cur->trial;
            if (cur->shift) cur->active = true;
      }
}

void vvp_fun_tchk_window::resolve_pending()
{
      static unsigned epoch = 0;
      pending = false;
      std::vector<vvp_fun_tchk_window*> dirty;
      dirty.swap(dirty_windows);
      for (auto*win : dirty) win->queued_ = false;
      const unsigned first_epoch = epoch + 1;
      for (auto*start : dirty) {
            // Already solved with an earlier group of this pass.
            if (start->stream[0]->mark >= first_epoch) continue;
            epoch += 1;
            // Collect the terminals and checks connected to this check.
            std::vector<vvp_fun_tchk_delay*> streams, todo;
            for (unsigned idx = 0; idx < 2; idx += 1)
                  if (start->stream[idx]->mark != epoch) {
                        start->stream[idx]->mark = epoch;
                        todo.push_back(start->stream[idx]);
                  }
            while (!todo.empty()) {
                  auto*cur = todo.back();
                  todo.pop_back();
                  streams.push_back(cur);
                  for (auto*win : cur->checks)
                        for (unsigned idx = 0; idx < 2; idx += 1)
                              if (win->stream[idx]->mark != epoch) {
                                    win->stream[idx]->mark = epoch;
                                    todo.push_back(win->stream[idx]);
                              }
            }
            // Each check is listed once, under its reference terminal.
            std::vector<vvp_fun_tchk_window*> windows;
            for (auto*cur : streams)
                  for (auto*win : cur->checks)
                        if (win->stream[0] == cur) windows.push_back(win);
            solve(windows, streams);
      }
}

void vvp_fun_tchk_window::recv_vec4(vvp_net_ptr_t port,
                                    const vvp_vector4_t& value, vvp_context_t)
{
      // Ports 0 and 1 are the raw reference and data terminals, ports 2 and
      // 3 their transport streams. A role listens to its stream only if that
      // stream is in use, so unshifted checks see the raw delivery.
      assert(port.port() < 4 && value.size() == 1);
      if (pending) resolve_pending();
      unsigned index = port.port() & 1;
      bool delayed = port.port() >= 2;
      if (stream[index]->active != delayed) return;
      if (vpip_tchk_all_off()) return;
      const vvp_time64_t now = delayed ? stream[index]->source_time()
                                       : schedule_simtime();
      vvp_bit4_t next = value.value(0);

      // If both terminals name the same signal, one delivery supplies both
      // roles. Do not let the duplicate fanout callbacks choose their order.
      if (stream[0] == stream[1]) {
            if (index != 0) return;
            bool ref_event = tchk_event_matches(reference_edge_, previous_[0], next);
            bool data_event = tchk_event_matches(data_edge_, previous_[0], next);
            previous_[0] = previous_[1] = next;
            // Sample both roles before a comparison can change a notifier.
            ref_event = ref_event && two_event_condition_satisfied(
                  *vpi.reference_condition, condition_values_[0]);
            data_event = data_event && two_event_condition_satisfied(
                  *vpi.data_condition, condition_values_[1]);
            process_events(now, ref_event, data_event);
            return;
      }

      int selected_edge = index == 0 ? reference_edge_ : data_edge_;
      bool matched = tchk_event_matches(selected_edge, previous_[index], next);
      previous_[index] = next;
      vpiHandle condition = index == 0 ? *vpi.reference_condition
                                      : *vpi.data_condition;
      matched = matched && two_event_condition_satisfied(condition,
                                                         condition_values_[index]);
      if (matched) process_events(now, index == 0, index == 1);
}

/* The window reaches from X before the reference event to Y after it, both
 * ends excluded. Simultaneous events are in it if both limits are positive.
 * If only Y is, the check is a lone $hold or $recovery, whose window starts
 * with the reference event: data that changes before the reference in the
 * same time step is outside. That order is known as long as both terminals
 * have the same delay. Otherwise it is lost, and the pair is reported. */
bool vvp_fun_tchk_window::in_window(vvp_time64_t reference_time,
                                    vvp_time64_t data_time,
                                    bool reference_closes) const
{
      const int64_t x = x_limit(), y = y_limit();
      if (!x && !y) return false;
      const int64_t before = (int64_t)(reference_time - data_time);
      if (before == 0) {
            if (x < 0 || y <= 0) return false;
            return x > 0 || !reference_closes
                || stream[0]->shift != stream[1]->shift;
      }
      return -y < before && before < x;
}

/* The time is that of the events at the terminals. They arrive here in the
 * order of the delayed terminals. */
void vvp_fun_tchk_window::process_events(vvp_time64_t now, bool reference_event,
                                         bool data_event)
{
      if (!reference_event && !data_event) return;
      // The timestamp condition enables whichever event opens a window, the
      // timecheck condition whichever event closes it (IEEE 1364-2005 15.5.1).
      // Without a signal the condition is the constant of its code.
      auto stamp_condition = [](vpiHandle condition, unsigned code) {
            return condition ? two_event_condition_satisfied(condition, code)
                             : code != 0;
      };
      const bool stamp_ok = stamp_condition(*vpi.timestamp_condition,
                                            stamp_condition_values[0]);
      const bool check_ok = stamp_condition(*vpi.timecheck_condition,
                                            stamp_condition_values[1]);
      const bool event[2] = {reference_event, data_event};
      if (stamp_ok) {
            for (unsigned idx = 0; idx < 2; idx += 1) {
                  if (!event[idx]) continue;
                  stamp_t&cur = stamp_[idx];
                  if (cur.have && cur.time != now) {
                        cur.earlier = cur.time;
                        cur.have_earlier = true;
                  }
                  cur.time = now;
                  cur.have = true;
            }
      }
      if (!check_ok) return;

      // Look at the latest opening event and, since one that coincides with
      // this event can be outside the window, at the one before it.
      for (unsigned idx = 0; idx < 2; idx += 1) {
            if (!event[idx]) continue;
            const stamp_t&open = stamp_[1-idx];
            const bool have[2] = {open.have, open.have_earlier};
            const vvp_time64_t time[2] = {open.time, open.earlier};
            for (unsigned cur = 0; cur < 2; cur += 1) {
                  if (!have[cur]) continue;
                  if (idx == 0 ? !in_window(now, time[cur], true)
                               : !in_window(time[cur], now, false)) continue;
                  // A declaration produces one notification even if a single
                  // aliased delivery supplies both roles.
                  int64_t interval = (int64_t)(now - time[cur]);
                  violation(now, idx == 0 && (interval != 0 || x_limit() > 0),
                            interval);
                  return;
            }
      }
}

void vvp_fun_tchk_window::violation(vvp_time64_t now, bool x_check,
                                    int64_t interval)
{
      assert(vpi.self && vpi.file_idx < file_names.size());
      if (enabled_ < 0) enabled_ = vpip_tchk_scope_enabled(vpi.scope) ? 1 : 0;
      if (!enabled_ || tchk_group_reported(group, now)) return;
      // Report the interval between the events at the cell terminals and the
      // limit as declared or annotated, not the adjusted values.
      const char*name = recrem_ ? (x_check ? "removal" : "recovery")
                                : (x_check ? "setup" : "hold");
      vpi_printf("Timing violation: %s %s at %g (module units), "
                 "interval=%g limit=%g, %s:%u, scope=%s\n",
                 recrem_ ? "$recrem" : "$setuphold", name,
                 vpip_time_to_scaled_real(now, vpi.scope),
                 tchk_signed_scaled_real(interval, vpi.scope),
                 tchk_signed_scaled_real(x_check ? x_limit() : y_limit(), vpi.scope),
                 file_names[vpi.file_idx], vpi.lineno,
                 vpi_get_str(vpiFullName, vpi.scope));
      notify_timing_violation(vpi.self, *vpi.notifier);
}

void vvp_fun_tchk_skew::violation(vvp_time64_t now, vvp_time64_t interval,
                                  int64_t limit)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group, now)) return;
      if (kind_ == NOCHANGE)
            vpi_printf("Timing violation: $nochange at %g (module units), "
                       "start offset=%g end offset=%g, %s:%u, scope=%s\n",
                       vpip_time_to_scaled_real(now, scope),
                       tchk_signed_scaled_real(limit_[0], scope),
                       tchk_signed_scaled_real(limit_[1], scope),
                       file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                       vpi_get_str(vpiFullName, scope));
      else
            vpi_printf("Timing violation: $%s at %g (module units), "
                       "interval=%g limit=%g, %s:%u, scope=%s\n",
                       name(), vpip_time_to_scaled_real(now, scope),
                       vpip_time_to_scaled_real(interval, scope),
                       tchk_signed_scaled_real(limit, scope),
                       file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                       vpi_get_str(vpiFullName, scope));
      // The event that opened the wait has passed its delayed terminal as
      // well by the time of the later of the two terminal delays.
      vvp_time64_t delay = 0;
      for (const auto*cur : stream) if (cur && cur->shift > delay) delay = cur->shift;
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_, delay);
}

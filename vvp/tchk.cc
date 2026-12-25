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
# include <cmath>
# include <cstring>
# include <fstream>
# include <string>
# include <unordered_map>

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

void tchk_add_off_scope(std::string name)
{
      size_t comment = name.find('#');
      if (comment != std::string::npos) name.erase(comment);
      size_t first = name.find_first_not_of(" \t\r\n");
      if (first == std::string::npos) return;
      size_t last = name.find_last_not_of(" \t\r\n");
      tchk_options.off_scopes.push_back(name.substr(first, last - first + 1));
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
                  std::ifstream file(arg + 15);
                  if (!file) {
                        vpi_printf("Timing check warning: cannot read %s\n", arg + 15);
                        continue;
                  }
                  std::string line;
                  while (std::getline(file, line)) tchk_add_off_scope(line);
            }
      }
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

// True if another check of the group already reported in this time step.
static bool tchk_group_reported(vvp_tchk_group*group)
{
      if (!group) return false;
      vvp_time64_t now = schedule_simtime();
      if (group->reported && group->time == now) return true;
      group->reported = true;
      group->time = now;
      return false;
}

/* Timing checks deliver the declared notifier and actual timing callback.
 * Retain #999's notifier convention without making a notifier mandatory. */
static void notify_timing_violation(vpiHandle check, vpiHandle notifier_handle)
{
      if (notifier_handle && !tchk_options.no_notifier) {
            __vpiSignal* notifier = dynamic_cast<__vpiSignal*>(notifier_handle);
            assert(notifier);
            vvp_signal_value* signal =
                  dynamic_cast<vvp_signal_value*>(notifier->node->fil);
            assert(signal);
            vvp_vector4_t old;
            signal->vec4_value(old);
            assert(old.size() == 1);
            // A Z notifier does not toggle, but must not suppress the callback.
            if (old.value(0) != BIT4_Z) {
                  // Toggle after the active events of this time step. The
                  // check and the cell's state element see the same edge in
                  // an arbitrary order; a notifier that changed first would
                  // be overwritten by the ordinary response to that edge.
                  // Several violations in one time step still toggle once
                  // each, so continue from a toggle that is already queued.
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
      }
      vpip_tchk_violation(check);
}

void vvp_fun_tchk_width::violation(vvp_time64_t now, vvp_time64_t width)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group)) return;
      vpi_printf("Timing violation: $width at %g (module units), "
                 "width=%g limit=%g threshold=%g, %s:%u, scope=%s\n",
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(width, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 vpip_time_to_scaled_real(threshold_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));

      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_);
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
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group)) return;
      vpi_printf("Timing violation: $period at %g (module units), "
                 "period=%g limit=%g, %s:%u, scope=%s\n",
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(period, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_);
}


vvp_fun_tchk_two_event::vvp_fun_tchk_two_event(int kind, int reference_edge,
                                              int data_edge,
                                              vvp_time64_t limit,
                                              unsigned reference_condition_value,
                                              unsigned data_condition_value)
: vpi_tchk(nullptr), kind_(kind), previous_{BIT4_X, BIT4_X},
  condition_values_{reference_condition_value, data_condition_value},
  reference_edge_(reference_edge), data_edge_(data_edge), limit_(limit),
  timestamp_(0), have_timestamp_(false)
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
            timestamp_ = now;
            have_timestamp_ = true;
      }
      if (!timecheck_event || !have_timestamp_) return;

      vvp_time64_t interval = now - timestamp_;
      // SETUP/REMOVAL exclude zero; HOLD/RECOVERY include it. Upper equality
      // is safe for all four. Missing history is distinct from a real t=0 event.
      bool include_zero = kind_ == vpiHold || kind_ == vpiRecovery;
      if ((include_zero || interval != 0) && interval < limit_)
            violation(now, interval);
}

void vvp_fun_tchk_two_event::violation(vvp_time64_t now, vvp_time64_t interval)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group)) return;
      vpi_printf("Timing violation: $%s at %g (module units), "
                 "interval=%g limit=%g, %s:%u, scope=%s\n",
                 name(),
                 vpip_time_to_scaled_real(now, scope),
                 vpip_time_to_scaled_real(interval, scope),
                 vpip_time_to_scaled_real(limit_, scope),
                 file_names[vpi_tchk->file_idx_], vpi_tchk->lineno_,
                 vpi_get_str(vpiFullName, scope));
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_);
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
  level_active_(false), have_data_(false), have_trail_(false),
  have_candidate_(false), lead_time_(0), trail_time_(0), last_data_time_(0),
  candidate_time_(0)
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
                  reference_event(two_event_condition_satisfied(
                        vpi_tchk->reference_condition_, condition_values_[0]));
            }
            return;
      }
      if (!tchk_event_matches(data_edge_, before, next) ||
          !two_event_condition_satisfied(vpi_tchk->data_condition_,
                                         condition_values_[1])) return;
      if (kind_ == NOCHANGE) nochange_data();
      else data_event();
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
      start_wait(1);
}

void vvp_fun_tchk_skew::data_event()
{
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
      } else if (!(event_based_ && remain_active_)) {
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
      if (shift == 0 && last_arrival_ == 0) {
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
      schedule_propagate_vector(port.ptr(), arrival - now, value);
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
  effective_{0, 0}, delta_(0), stamp_time_{0, 0}, have_stamp_{false, false},
  queued_(true), enabled_(-1)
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

/* Longest-path relaxation of the difference constraints lo <= d_data - d_ref
 * <= hi of every active check, starting from zero delay on every terminal.
 * This yields the smallest nonnegative delays, or fails when a cycle of
 * constraints cannot be met. */
bool vvp_fun_tchk_window::relax(const std::vector<vvp_fun_tchk_window*>&windows,
                                const std::vector<vvp_fun_tchk_delay*>&streams)
{
      for (auto*cur : streams) cur->trial = 0;
      for (size_t round = 0; round < streams.size() + 2; round += 1) {
            bool changed = false;
            for (auto*win : windows) {
                  const int64_t x = win->x_limit(), y = win->y_limit();
                  // A check with two zero limits never fires and does not
                  // constrain the delays.
                  if (!x && !y) continue;
                  // A negative limit keeps one tick of margin, and leaves at
                  // least one tick of the opposite window, so the delayed
                  // events never coincide at the edge of the window.
                  int64_t lo = y < 0 ? -y + 1 : -y;
                  int64_t hi = x < 0 ? x - 1 : x;
                  if (y < 0 && x > 0) hi = x - 1;
                  if (x < 0 && y > 0) lo = -(y - 1);
                  if (lo > hi) return false;
                  int64_t&d_ref = win->stream[0]->trial;
                  int64_t&d_data = win->stream[1]->trial;
                  if (win->stream[0] == win->stream[1]) {
                        if (lo > 0 || hi < 0) return false;
                        continue;
                  }
                  if (d_data - d_ref < lo) { d_data = d_ref + lo; changed = true; }
                  if (d_data - d_ref > hi) { d_ref = d_data - hi; changed = true; }
            }
            if (!changed) return true;
      }
      return false;
}

void vvp_fun_tchk_window::solve(const std::vector<vvp_fun_tchk_window*>&windows,
                                const std::vector<vvp_fun_tchk_delay*>&streams)
{
      for (auto*win : windows) {
            win->applied_[0] = win->limit_[0];
            win->applied_[1] = win->limit_[1];
      }
      // IEEE 1364-2005 15.5.1: when the delays cannot be resolved, the
      // smallest negative limit is set to zero and the solution retried.
      while (!relax(windows, streams)) {
            vvp_fun_tchk_window*worst = nullptr;
            unsigned slot = 0;
            for (auto*win : windows) {
                  if (!win->applied_[0] && !win->applied_[1]) continue;
                  for (unsigned idx = 0; idx < 2; idx += 1)
                        if (win->applied_[idx] < 0 &&
                            (!worst || win->applied_[idx] < worst->applied_[slot])) {
                              worst = win;
                              slot = idx;
                        }
            }
            if (!worst) break;
            static const char*const names[2][2] = {{"setup", "hold"},
                                                  {"recovery", "removal"}};
            vpi_printf("Timing check warning: negative %s limit %g of %s cannot be "
                       "met together with the other limits on its terminals; "
                       "using zero, %s:%u, scope=%s\n",
                       names[worst->recrem_][slot],
                       tchk_signed_scaled_real(worst->applied_[slot], worst->vpi.scope),
                       worst->recrem_ ? "$recrem" : "$setuphold",
                       file_names[worst->vpi.file_idx], worst->vpi.lineno,
                       vpi_get_str(vpiFullName, worst->vpi.scope));
            worst->applied_[slot] = 0;
      }
      // Events recorded before this solution keep their place in time: move
      // each timestamp by the change of its terminal's delay.
      for (auto*win : windows)
            for (unsigned idx = 0; idx < 2; idx += 1)
                  if (win->have_stamp_[idx])
                        win->stamp_time_[idx] += (vvp_time64_t)
                              (win->stream[idx]->trial - (int64_t)win->stream[idx]->shift);
      for (auto*cur : streams) cur->shift = (vvp_time64_t)cur->trial;
      for (auto*win : windows) {
            const int64_t x = win->x_limit(), y = win->y_limit();
            win->delta_ = win->stream[1]->trial - win->stream[0]->trial;
            if (!x && !y) {
                  win->effective_[0] = win->effective_[1] = 0;
            } else {
                  win->effective_[0] = x - win->delta_;
                  win->effective_[1] = y + win->delta_;
                  assert(win->effective_[0] >= 0 && win->effective_[1] >= 0);
            }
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
      // 3 their transport streams. A role listens to its stream only while
      // that stream is shifted, so unshifted checks see the raw delivery.
      assert(port.port() < 4 && value.size() == 1);
      if (pending) resolve_pending();
      unsigned index = port.port() & 1;
      bool delayed = port.port() >= 2;
      if ((stream[index]->shift != 0) != delayed) return;
      if (vpip_tchk_all_off()) return;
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
            process_events(ref_event, data_event);
            return;
      }

      int selected_edge = index == 0 ? reference_edge_ : data_edge_;
      bool matched = tchk_event_matches(selected_edge, previous_[index], next);
      previous_[index] = next;
      vpiHandle condition = index == 0 ? *vpi.reference_condition
                                      : *vpi.data_condition;
      matched = matched && two_event_condition_satisfied(condition,
                                                         condition_values_[index]);
      if (matched) process_events(index == 0, index == 1);
}

void vvp_fun_tchk_window::process_events(bool reference_event, bool data_event)
{
      if (!reference_event && !data_event) return;
      vvp_time64_t now = schedule_simtime();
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
      if (stamp_ok) {
            if (reference_event) { stamp_time_[0] = now; have_stamp_[0] = true; }
            if (data_event) { stamp_time_[1] = now; have_stamp_[1] = true; }
      }

      // With two positive limits, the combined check includes simultaneous
      // events in either order. With a zero side, retain the corresponding
      // standalone window; two zero limits therefore never violate.
      const vvp_time64_t x = effective_[0], y = effective_[1];
      if ((!x && !y) || !check_ok) return;
      bool x_violation = false, y_violation = false;
      vvp_time64_t x_interval = 0, y_interval = 0;
      // A timestamp can lie ahead of this event only if its terminal's
      // delay grew after it was recorded; that event has not arrived yet.
      if (reference_event && have_stamp_[1] && stamp_time_[1] <= now) {
            x_interval = now - stamp_time_[1];
            bool include_zero = x != 0 && y != 0;
            x_violation = (include_zero || x_interval != 0) && x_interval < x;
      }
      if (data_event && have_stamp_[0] && stamp_time_[0] <= now) {
            y_interval = now - stamp_time_[0];
            y_violation = y_interval < y;
      }
      // A declaration produces one notification even if a single aliased
      // delivery supplies both roles and lies in both positive windows.
      if (x_violation || y_violation)
            violation(now, x_violation, x_violation ? x_interval : y_interval);
}

void vvp_fun_tchk_window::violation(vvp_time64_t now, bool x_check,
                                    vvp_time64_t interval)
{
      assert(vpi.self && vpi.file_idx < file_names.size());
      if (enabled_ < 0) enabled_ = vpip_tchk_scope_enabled(vpi.scope) ? 1 : 0;
      if (!enabled_ || tchk_group_reported(group)) return;
      // Report the interval between the events at the cell terminals and the
      // limit as declared or annotated, not the adjusted values.
      const char*name = recrem_ ? (x_check ? "removal" : "recovery")
                                : (x_check ? "setup" : "hold");
      int64_t raw_interval = x_check ? (int64_t)interval + delta_
                                     : (int64_t)interval - delta_;
      int64_t raw_limit = x_check ? x_limit() : y_limit();
      // The check ran when the delayed copy of the closing event arrived.
      // Report the time of that event at the cell terminal.
      now -= stream[x_check ? 0 : 1]->shift;
      vpi_printf("Timing violation: %s %s at %g (module units), "
                 "interval=%g limit=%g, %s:%u, scope=%s\n",
                 recrem_ ? "$recrem" : "$setuphold", name,
                 vpip_time_to_scaled_real(now, vpi.scope),
                 tchk_signed_scaled_real(raw_interval, vpi.scope),
                 tchk_signed_scaled_real(raw_limit, vpi.scope),
                 file_names[vpi.file_idx], vpi.lineno,
                 vpi_get_str(vpiFullName, vpi.scope));
      notify_timing_violation(vpi.self, *vpi.notifier);
}

void vvp_fun_tchk_skew::violation(vvp_time64_t now, vvp_time64_t interval,
                                  int64_t limit)
{
      assert(vpi_tchk && vpi_tchk->file_idx_ < file_names.size());
      __vpiScope* scope = vpi_tchk->scope_;
      if (!vpip_tchk_scope_enabled(scope) || tchk_group_reported(group)) return;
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
      notify_timing_violation(vpi_tchk, vpi_tchk->notifier_);
}

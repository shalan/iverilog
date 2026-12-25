#ifndef IVL_tchk_H
#define IVL_tchk_H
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

# include "vvp_net.h"
# include <deque>
# include <vector>
# include <cstdint>
# include "vpi_user.h"

class __vpiScope;
class __vpiTchkWidth;
class __vpiTchkPeriod;
class __vpiTchkTwoEvent;
class __vpiTchkSkew;
class __vpiTchkRecRem;
class __vpiTchkSetupHold;

// The record values use the declaring module's units. Reject values that
// cannot be rounded to its precision and represented in simulator ticks.
bool vpip_tchk_delay_to_ticks(double value, const __vpiScope* scope,
                               vvp_time64_t& ticks);

class vvp_fun_tchk_delay;
class vvp_fun_tchk_skew;

// The single-bit checks made from one declaration with a vector terminal
// share a group. Bits that change in the same time step count as one
// transition, so the group reports one violation per time step.
struct vvp_tchk_group {
      // True if the group already reported a violation whose closing event
      // happened at this time. The bits can have different terminal delays,
      // so reports for an earlier time can still come in.
      bool reported(vvp_time64_t time);
      // The skew checks of the group with equal limits act as one check.
      std::vector<vvp_fun_tchk_skew*> skews;
      bool skews_changed = false;
    private:
      std::deque<vvp_time64_t> times_;
};

class vvp_fun_tchk_width : public vvp_net_fun_t {
    public:
      vvp_fun_tchk_width(int start_edge, vvp_time64_t limit,
                         vvp_time64_t threshold, unsigned condition_code);
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t) override;
      __vpiTchkWidth* vpi_tchk;
      vvp_tchk_group* group = nullptr;
      vvp_fun_tchk_delay* stream = nullptr;

    private:
      vvp_bit4_t previous_;
      unsigned condition_code_;
      int start_edge_;
      int close_edge_;
      vvp_time64_t limit_;
      vvp_time64_t threshold_;
      vvp_time64_t opening_time_;
      bool have_opening_;
      void violation(vvp_time64_t now, vvp_time64_t width);
      friend class __vpiTchkWidth;
};

class vvp_fun_tchk_period : public vvp_net_fun_t {
    public:
      vvp_fun_tchk_period(int reference_edge, vvp_time64_t limit,
                          unsigned condition_code);
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t) override;
      __vpiTchkPeriod* vpi_tchk;
      vvp_tchk_group* group = nullptr;
      vvp_fun_tchk_delay* stream = nullptr;

    private:
      vvp_bit4_t previous_;
      unsigned condition_code_;
      int reference_edge_;
      vvp_time64_t limit_;
      vvp_time64_t reference_time_;
      bool have_reference_;
      void violation(vvp_time64_t now, vvp_time64_t period);
      friend class __vpiTchkPeriod;
};

/* Standalone SETUP/HOLD and RECOVERY/REMOVAL share terminal/limit storage.
 * Each kind selects its timestamp role and lower endpoint explicitly. */
class vvp_fun_tchk_two_event : public vvp_net_fun_t {
    public:
      vvp_fun_tchk_two_event(int kind, int reference_edge, int data_edge,
                             vvp_time64_t limit, unsigned reference_condition_value,
                             unsigned data_condition_value);
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t) override;
      __vpiTchkTwoEvent* vpi_tchk;
      vvp_tchk_group* group = nullptr;
      vvp_fun_tchk_delay* stream[2] = {nullptr, nullptr};

    private:
      int kind_;
      const char* name() const;
      vvp_bit4_t previous_[2];
      unsigned condition_values_[2];
      int reference_edge_;
      int data_edge_;
      vvp_time64_t limit_;
      // The latest timestamp event, and the latest one of an earlier time.
      vvp_time64_t timestamp_, earlier_timestamp_;
      bool have_timestamp_, have_earlier_;
      void process_events(bool reference_event, bool data_event);
      void violation(vvp_time64_t now, vvp_time64_t interval);
      friend class __vpiTchkTwoEvent;
};

/* $skew, $timeskew, $fullskew and $nochange (IEEE 1364-2005 15.3.2-15.3.6).
 *
 * The three skew checks wait, after an event on one terminal, for the event
 * on the other terminal:
 *
 *   $skew      every data event later than the limit after the latest
 *              reference event is a violation.
 *   $timeskew  a reference event starts a wait for the data event. By
 *              default a timer reports the violation when the limit runs
 *              out. The check is dormant after that, and after a data event
 *              in time, until the next reference event. With the event
 *              based flag it acts as $skew but is dormant after it has
 *              reported a violation.
 *   $fullskew  as $timeskew in both directions: limit 0 for the data event
 *              after a reference event, limit 1 for the reference event
 *              after a data event.
 *
 * A reference event whose condition is false makes $timeskew and $fullskew
 * dormant unless the remain active flag is set. Events on both terminals
 * in one time step never violate.
 *
 * A change of one or more bits of a vector terminal is one event, so the
 * single-bit checks made from one declaration share the state of the first.
 *
 * $nochange reports a data event between the leading edge of the reference
 * minus the start offset (limit 0) and its trailing edge plus the end
 * offset (limit 1). Negative offsets shrink the window. */
class vvp_fun_tchk_skew : public vvp_net_fun_t {
    public:
      enum kind_t { SKEW = 0, TIMESKEW = 1, FULLSKEW = 2, NOCHANGE = 3 };
      vvp_fun_tchk_skew(kind_t kind, int reference_edge, int data_edge,
                        int64_t limit, int64_t limit2,
                        bool event_based, bool remain_active,
                        unsigned reference_condition_value,
                        unsigned data_condition_value);
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t) override;
      __vpiTchkSkew* vpi_tchk;
      vvp_tchk_group* group = nullptr;
      vvp_fun_tchk_delay* stream[2] = {nullptr, nullptr};

      kind_t kind() const { return kind_; }
      const char* name() const;
      int reference_edge() const { return reference_edge_; }
      int data_edge() const { return data_edge_; }
      int64_t limit(unsigned idx) const { return limit_[idx]; }
      void set_limit(unsigned idx, int64_t value)
      {
            limit_[idx] = value;
            if (group) group->skews_changed = true;
      }

      // Runs after the other events of a time step: a timer ran out, or a
      // violation found during the step is reported.
      void end_of_step(bool timer, unsigned serial);

    private:
      kind_t kind_;
      vvp_bit4_t previous_[2];
      unsigned condition_values_[2];
      int reference_edge_, data_edge_;
      int64_t limit_[2];
      bool event_based_, remain_active_;

      // The skew checks: 0 dormant, 1 waiting for the data event, 2 waiting
      // for the reference event, since wait_time_.
      int waiting_;
      vvp_time64_t wait_time_;
      unsigned timer_serial_;
      // A violation found in this time step. It is dropped if the other
      // terminal has an event in the same step.
      bool pending_;
      unsigned pending_terminal_;
      vvp_time64_t pending_time_, pending_interval_;
      int64_t pending_limit_;

      // $nochange
      bool level_active_, have_trail_, have_candidate_;
      vvp_time64_t lead_time_, trail_time_, candidate_time_;

      bool have_data_, have_reference_;
      vvp_time64_t last_data_time_, last_reference_time_;
      vvp_fun_tchk_skew* leader_;

      vvp_fun_tchk_skew* leader();
      bool same_transition(bool&have, vvp_time64_t&last) const;
      void reference_event(bool condition);
      void data_event();
      void nochange_reference(vvp_bit4_t before, vvp_bit4_t after);
      void nochange_data();
      void start_wait(int waiting);
      void stop_wait();
      void defer_violation(unsigned terminal, vvp_time64_t interval, int64_t limit);
      void violation(vvp_time64_t now, vvp_time64_t interval, int64_t limit);
};

class vvp_fun_tchk_window;

// The run-time switches for timing checks (+notimingchecks, +no_notifier,
// +tchk_off=<scope>, +tchk_off_file=<file>).
bool vpip_tchk_all_off();
bool vpip_tchk_scope_enabled(__vpiScope* scope);

// A raw terminal has one transport stream per instance, shared by every
// $setuphold/$recrem that names it and by its named delayed nets. The shift
// is the delay the negative-limit solver assigned to this terminal. Once a
// stream has been shifted it stays in use, also when a later annotation
// removes the shift, so that events in flight keep their order.
class vvp_fun_tchk_delay : public vvp_net_fun_t {
    public:
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t context) override;
      std::vector<vvp_fun_tchk_window*> checks;
      vvp_time64_t shift = 0;
      bool active = false;
      bool has_named_terminal = false;
      // When the event that is delivered now happened at the terminal.
      vvp_time64_t source_time() const;
      // Scratch state of the delay solver.
      int64_t trial = 0;
      unsigned mark = 0;
    private:
      vvp_time64_t last_arrival_ = 0;
      struct transit_t { vvp_time64_t arrival, source; };
      std::deque<transit_t> transit_;
};

/* $setuphold and $recrem are the same two-sided window check. In terms of
 * the declared reference and data terminals:
 *
 *   X: stamp on the data event, check on the reference event
 *      ($setuphold setup limit, $recrem removal limit)
 *   Y: stamp on the reference event, check on the data event
 *      ($setuphold hold limit, $recrem recovery limit)
 *
 * Either limit may be negative. The check is then made on delayed copies
 * of the terminals (IEEE 1364-2005 15.5): with terminal delays d_ref and
 * d_data, the limits become X - (d_data - d_ref) and Y + (d_data - d_ref).
 * The delays are chosen per connected group of checks so that every
 * adjusted limit is positive, except that a limit of zero may stay zero.
 * A cell that uses the delayed nets then samples the old value when the
 * data changes at or after the end of the window, and the new value when
 * it changes at or before the start.
 *
 * The delays decide when an event reaches the check. Whether two events
 * violate it follows from the times when they happened at the terminals. */
class vvp_fun_tchk_window : public vvp_net_fun_t {
    public:
      vvp_fun_tchk_window(bool recrem, int reference_edge, int data_edge,
                          int64_t first_limit, int64_t second_limit,
                          unsigned reference_condition_value,
                          unsigned data_condition_value);
      void recv_vec4(vvp_net_ptr_t port, const vvp_vector4_t& value,
                     vvp_context_t) override;

      // Limits in declaration order (setup, hold) or (recovery, removal),
      // in signed simulation ticks.
      int64_t limit(unsigned idx) const { return limit_[idx]; }
      void set_limits(int64_t first, int64_t second);
      // Larger ones do not leave the solver room to add them up.
      static const int64_t max_limit = INT64_MAX / 4;
      int reference_edge() const { return reference_edge_; }
      int data_edge() const { return data_edge_; }

      // Recompute terminal delays after limits changed. Deferred to the
      // next terminal event so a whole SDF file is seen before solving.
      static bool pending;
      static void resolve_pending();

      vvp_fun_tchk_delay* stream[2];        // reference, data
      vvp_tchk_group* group = nullptr;
      unsigned stamp_condition_values[2];  // timestamp, timecheck

      // The VPI object that owns this check. Its handles are resolved
      // after the netlist is linked, so keep their addresses.
      struct {
            vpiHandle self;
            vpiHandle* reference;
            vpiHandle* data;
            vpiHandle* notifier;
            vpiHandle* reference_condition;
            vpiHandle* data_condition;
            vpiHandle* timestamp_condition;
            vpiHandle* timecheck_condition;
            __vpiScope* scope;
            unsigned file_idx, lineno;
      } vpi;

    private:
      bool recrem_;
      vvp_bit4_t previous_[2];
      int reference_edge_, data_edge_;
      unsigned condition_values_[2];
      int64_t limit_[2];      // as declared or annotated
      int64_t applied_[2];    // after an unsatisfiable negative limit is zeroed
      // The latest event of each terminal that opens a window, and the
      // latest one of an earlier time, in time at the terminal.
      struct stamp_t {
            vvp_time64_t time = 0, earlier = 0;
            bool have = false, have_earlier = false;
      } stamp_[2];
      bool tied_;             // two zero limits: keep the terminals aligned
      bool queued_;
      int enabled_;
      int64_t x_limit() const { return applied_[recrem_ ? 1 : 0]; }
      int64_t y_limit() const { return applied_[recrem_ ? 0 : 1]; }
      void process_events(vvp_time64_t now, bool reference_event, bool data_event);
      bool in_window(vvp_time64_t reference_time, vvp_time64_t data_time,
                     bool reference_closes) const;
      void violation(vvp_time64_t now, bool x_check, int64_t interval);
      bool delay_range(int64_t&lo, int64_t&hi) const;
      static bool relax(const std::vector<vvp_fun_tchk_window*>&windows,
                        const std::vector<vvp_fun_tchk_delay*>&streams);
      static void solve(const std::vector<vvp_fun_tchk_window*>&windows,
                        const std::vector<vvp_fun_tchk_delay*>&streams);
};

class vvp_fun_tchk_recrem : public vvp_fun_tchk_window {
    public:
      vvp_fun_tchk_recrem(int reference_edge, int data_edge,
                          int64_t recovery_limit, int64_t removal_limit,
                          unsigned reference_condition_value,
                          unsigned data_condition_value)
      : vvp_fun_tchk_window(true, reference_edge, data_edge, recovery_limit,
                            removal_limit, reference_condition_value,
                            data_condition_value) { }
};

class vvp_fun_tchk_setuphold : public vvp_fun_tchk_window {
    public:
      vvp_fun_tchk_setuphold(int reference_edge, int data_edge,
                             int64_t setup_limit, int64_t hold_limit,
                             unsigned reference_condition_value,
                             unsigned data_condition_value)
      : vvp_fun_tchk_window(false, reference_edge, data_edge, setup_limit,
                            hold_limit, reference_condition_value,
                            data_condition_value) { }
};

#endif

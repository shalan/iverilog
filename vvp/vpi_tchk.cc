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
# include <cmath>
# include <cstdint>
# include "vpi_priv.h"

/* The supported case-equality qualifier has a small, standard expression
 * graph. It is descriptive metadata: timing evaluation still uses the
 * existing condition signal and wanted value in the timing-check functor. */
class __vpiTchkCondition : public __vpiHandle {
    public:
      __vpiTchkCondition(vpiHandle signal, unsigned wanted)
      : wanted_(wanted)
      {
            operands_[0] = signal;
            operands_[1] = vpip_make_binary_const(1, wanted ? "1" : "0");
      }

      ~__vpiTchkCondition() override
      {
            delete operands_[1];
      }

      __vpiTchkCondition(const __vpiTchkCondition&) = delete;
      __vpiTchkCondition& operator=(const __vpiTchkCondition&) = delete;

      int get_type_code(void) const override { return vpiOperation; }

      int vpi_get(int code) override
      {
            switch (code) {
                case vpiOpType: return vpiCaseEqOp;
                case vpiSize: return 1;
                case vpiSigned: return 0;
                default: return vpiUndefined;
            }
      }

      char* vpi_get_str(int code) override
      {
            if (code == vpiOpType)
                  return const_cast<char*>("vpiCaseEqOp");
            if (code != vpiDecompile) return nullptr;
            const char* name = ::vpi_get_str(vpiName, operands_[0]);
            if (!name) return nullptr;
            // Escaping also handles local identifiers containing punctuation.
            decompile_ = "\\";
            decompile_ += name;
            decompile_ += wanted_ ? " === 1'b1" : " === 1'b0";
            return const_cast<char*>(decompile_.c_str());
      }

      vpiHandle vpi_iterate(int code) override
      {
            return code == vpiOperand
                  ? vpip_make_iterator(2, operands_, false) : nullptr;
      }

      void vpi_get_value(p_vpi_value value) override
      {
            s_vpi_value input;
            input.format = vpiScalarVal;
            operands_[0]->vpi_get_value(&input);
            bool equal = input.value.scalar == (wanted_ ? vpi1 : vpi0);
            vvp_vector4_t result(1, equal ? BIT4_1 : BIT4_0);
            vpip_vec4_get_value(result, 1, false, value);
      }

    private:
      vpiHandle operands_[2];
      unsigned wanted_;
      std::string decompile_;
};

__vpiTchkRefTerm::__vpiTchkRefTerm(int edge_val, vpiHandle expr,
                                 vpiHandle condition, unsigned condition_mode)
: edge_(edge_val), expr_(expr), condition_(condition), owns_condition_(false)
{
      if (condition && condition_mode != 2) {
            condition_ = new __vpiTchkCondition(condition, condition_mode);
            owns_condition_ = true;
      }
}

__vpiTchkRefTerm::~__vpiTchkRefTerm()
{
      if (owns_condition_) delete condition_;
}

__vpiTchkWidth::__vpiTchkWidth(__vpiScope* scope, unsigned file_idx,
                               unsigned lineno, vvp_fun_tchk_width* fun, unsigned condition_form)
: reference_(nullptr), notifier_(nullptr), condition_(nullptr),
  condition_form_(condition_form), scope_(scope),
  file_idx_(file_idx),
  lineno_(lineno), fun_(fun), reference_term_(nullptr)
{
}

__vpiTchkWidth::~__vpiTchkWidth()
{
      delete reference_term_;
}

int __vpiTchkWidth::vpi_get(int code)
{
      switch (code) {
          case vpiTchkType: return vpiWidth;
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

vpiHandle __vpiTchkWidth::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        fun_->start_edge_ == 1 ? vpiPosedge : vpiNegedge,
                        reference_, condition_form_ == 3 ? nullptr : condition_, condition_form_);
            return reference_term_;
          case vpiTchkDataTerm: return nullptr;
          default: return nullptr;
      }
}

void __vpiTchkWidth::vpi_get_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da) return;
      delays->da[0].type = delays->time_type;
      if (delays->time_type == vpiScaledRealTime) {
            delays->da[0].real = vpip_time_to_scaled_real(fun_->limit_, scope_);
      } else if (delays->time_type == vpiSimTime) {
            delays->da[0].high = fun_->limit_ >> 32;
            delays->da[0].low = fun_->limit_ & 0xffffffff;
      }
}

void __vpiTchkWidth::vpi_put_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da ||
          delays->mtm_flag || delays->append_flag || delays->pulsere_flag) return;
      vvp_time64_t value;
      if (delays->time_type == vpiScaledRealTime) {
            if (!vpip_tchk_delay_to_ticks(delays->da[0].real, scope_, value)) {
                  vpi_printf("VPI ERROR: invalid WIDTH limit\n");
                  return;
            }
      } else if (delays->time_type == vpiSimTime) {
            value = ((vvp_time64_t) delays->da[0].high << 32) | delays->da[0].low;
      } else return;
      fun_->limit_ = value;
}

__vpiTchkPeriod::__vpiTchkPeriod(__vpiScope* scope, unsigned file_idx,
                               unsigned lineno, vvp_fun_tchk_period* fun, unsigned condition_form)
: reference_(nullptr), notifier_(nullptr), condition_(nullptr),
  condition_form_(condition_form), scope_(scope),
  file_idx_(file_idx),
  lineno_(lineno), fun_(fun), reference_term_(nullptr)
{
}

__vpiTchkPeriod::~__vpiTchkPeriod()
{
      delete reference_term_;
}

int __vpiTchkPeriod::vpi_get(int code)
{
      switch (code) {
          case vpiTchkType: return vpiPeriod;
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

vpiHandle __vpiTchkPeriod::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        fun_->reference_edge_ == 1 ? vpiPosedge : vpiNegedge,
                        reference_, condition_form_ == 3 ? nullptr : condition_, condition_form_);
            return reference_term_;
          case vpiTchkDataTerm: return nullptr;
          default: return nullptr;
      }
}

void __vpiTchkPeriod::vpi_get_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da) return;
      delays->da[0].type = delays->time_type;
      if (delays->time_type == vpiScaledRealTime) {
            delays->da[0].real = vpip_time_to_scaled_real(fun_->limit_, scope_);
      } else if (delays->time_type == vpiSimTime) {
            delays->da[0].high = fun_->limit_ >> 32;
            delays->da[0].low = fun_->limit_ & 0xffffffff;
      }
}

void __vpiTchkPeriod::vpi_put_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da ||
          delays->mtm_flag || delays->append_flag || delays->pulsere_flag) return;
      vvp_time64_t value;
      if (delays->time_type == vpiScaledRealTime) {
            if (!vpip_tchk_delay_to_ticks(delays->da[0].real, scope_, value)) {
                  vpi_printf("VPI ERROR: invalid PERIOD limit\n");
                  return;
            }
      } else if (delays->time_type == vpiSimTime) {
            value = ((vvp_time64_t) delays->da[0].high << 32) | delays->da[0].low;
      } else return;
      fun_->limit_ = value;
}

__vpiTchkTwoEvent::__vpiTchkTwoEvent(__vpiScope* scope, unsigned file_idx,
                                     unsigned lineno,
                                     vvp_fun_tchk_two_event* fun)
: reference_(nullptr), data_(nullptr), notifier_(nullptr),
  reference_condition_(nullptr), data_condition_(nullptr),
  reference_condition_mode_(2), data_condition_mode_(2), scope_(scope),
  file_idx_(file_idx), lineno_(lineno), fun_(fun),
  reference_term_(nullptr), data_term_(nullptr)
{
}

__vpiTchkTwoEvent::~__vpiTchkTwoEvent()
{
      delete reference_term_;
      delete data_term_;
}

int __vpiTchkTwoEvent::vpi_get(int code)
{
      switch (code) {
          case vpiTchkType: return fun_->kind_;
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

static int tchk_vpi_edge(int selected_edge)
{
      if (selected_edge == 1) return vpiPosedge;
      if (selected_edge == -1) return vpiNegedge;
      return vpiNoEdge;
}

vpiHandle __vpiTchkTwoEvent::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->reference_edge_), reference_,
                        reference_condition_, reference_condition_mode_);
            return reference_term_;
          case vpiTchkDataTerm:
            if (!data_term_ && data_)
                  data_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->data_edge_), data_,
                        data_condition_, data_condition_mode_);
            return data_term_;
          default: return nullptr;
      }
}

void __vpiTchkTwoEvent::vpi_get_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da) return;
      delays->da[0].type = delays->time_type;
      if (delays->time_type == vpiScaledRealTime) {
            delays->da[0].real = vpip_time_to_scaled_real(fun_->limit_, scope_);
      } else if (delays->time_type == vpiSimTime) {
            delays->da[0].high = fun_->limit_ >> 32;
            delays->da[0].low = fun_->limit_ & 0xffffffff;
      }
}

void __vpiTchkTwoEvent::vpi_put_delays(p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 1 || !delays->da ||
          delays->mtm_flag || delays->append_flag || delays->pulsere_flag) return;
      vvp_time64_t value;
      if (delays->time_type == vpiScaledRealTime) {
            if (!vpip_tchk_delay_to_ticks(delays->da[0].real, scope_, value)) {
                  vpi_printf("VPI ERROR: invalid %s limit\n",
                             fun_->kind_ == vpiSetup ? "SETUP" :
                             fun_->kind_ == vpiHold ? "HOLD" :
                             fun_->kind_ == vpiRecovery ? "RECOVERY" : "REMOVAL");
                  return;
            }
      } else if (delays->time_type == vpiSimTime) {
            value = ((vvp_time64_t) delays->da[0].high << 32) | delays->da[0].low;
      } else return;
      fun_->limit_ = value;
}

__vpiTchkSkew::__vpiTchkSkew(__vpiScope* scope, unsigned file_idx,
                             unsigned lineno, vvp_fun_tchk_skew* fun)
: reference_(nullptr), data_(nullptr), notifier_(nullptr),
  reference_condition_(nullptr), data_condition_(nullptr),
  reference_condition_mode_(2), data_condition_mode_(2), scope_(scope),
  file_idx_(file_idx), lineno_(lineno), fun_(fun),
  reference_term_(nullptr), data_term_(nullptr)
{
}

__vpiTchkSkew::~__vpiTchkSkew()
{
      delete reference_term_;
      delete data_term_;
}

int __vpiTchkSkew::vpi_get(int code)
{
      static const int types[] = {vpiSkew, vpiTimeskew, vpiFullskew, vpiNoChange};
      switch (code) {
          case vpiTchkType: return types[fun_->kind()];
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

vpiHandle __vpiTchkSkew::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->reference_edge()), reference_,
                        reference_condition_, reference_condition_mode_);
            return reference_term_;
          case vpiTchkDataTerm:
            if (!data_term_ && data_)
                  data_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->data_edge()), data_,
                        data_condition_, data_condition_mode_);
            return data_term_;
          default: return nullptr;
      }
}

/* $skew and $timeskew have one limit. $fullskew has two, and $nochange has
 * the start and end edge offsets, which may be negative. */
void __vpiTchkSkew::vpi_get_delays(p_vpi_delay delays)
{
      const bool two = fun_->kind() == vvp_fun_tchk_skew::FULLSKEW
                    || fun_->kind() == vvp_fun_tchk_skew::NOCHANGE;
      if (!delays || delays->no_of_delays != (two ? 2 : 1) || !delays->da) return;
      for (int idx = 0; idx < delays->no_of_delays; idx += 1) {
            int64_t ticks = fun_->limit(idx);
            delays->da[idx].type = delays->time_type;
            if (delays->time_type == vpiScaledRealTime) {
                  double value = vpip_time_to_scaled_real(
                        (vvp_time64_t)(ticks < 0 ? -ticks : ticks), scope_);
                  delays->da[idx].real = ticks < 0 ? -value : value;
            } else if (delays->time_type == vpiSimTime) {
                  delays->da[idx].high = (uint64_t)ticks >> 32;
                  delays->da[idx].low = (uint64_t)ticks & 0xffffffff;
            }
      }
}

void __vpiTchkSkew::vpi_put_delays(p_vpi_delay delays)
{
      const bool offsets = fun_->kind() == vvp_fun_tchk_skew::NOCHANGE;
      const bool two = offsets || fun_->kind() == vvp_fun_tchk_skew::FULLSKEW;
      if (!delays || delays->no_of_delays != (two ? 2 : 1) || !delays->da ||
          delays->mtm_flag || delays->append_flag || delays->pulsere_flag) return;
      int64_t values[2] = {0, 0};
      for (int idx = 0; idx < delays->no_of_delays; idx += 1) {
            if (delays->time_type == vpiScaledRealTime) {
                  double real = delays->da[idx].real;
                  vvp_time64_t ticks;
                  if ((real < 0 && !offsets) ||
                      !vpip_tchk_delay_to_ticks(real < 0 ? -real : real, scope_, ticks) ||
                      ticks > (vvp_time64_t)INT64_MAX) {
                        vpi_printf("VPI ERROR: invalid $%s limit\n", fun_->name());
                        return;
                  }
                  values[idx] = real < 0 ? -(int64_t)ticks : (int64_t)ticks;
            } else if (delays->time_type == vpiSimTime) {
                  values[idx] = (int64_t)(((uint64_t)delays->da[idx].high << 32)
                                          | delays->da[idx].low);
            } else return;
      }
      for (int idx = 0; idx < delays->no_of_delays; idx += 1)
            fun_->set_limit(idx, values[idx]);
}

int __vpiTchkRefTerm::vpi_get(int code)
{
      return code == vpiEdge ? edge_ : vpiUndefined;
}

vpiHandle __vpiTchkRefTerm::vpi_handle(int code)
{
      switch (code) {
          case vpiExpr: return expr_;
          case vpiCondition: return condition_;
          default: return nullptr;
      }
}


__vpiTchkRecRem::__vpiTchkRecRem(__vpiScope* scope, unsigned /*file_idx*/,
                                       unsigned lineno,
                                       vvp_fun_tchk_recrem* fun)
: reference_(nullptr), data_(nullptr), notifier_(nullptr),
  reference_condition_(nullptr), data_condition_(nullptr),
  reference_condition_mode_(1), data_condition_mode_(1), scope_(scope),
  lineno_(lineno), fun_(fun),
  reference_term_(nullptr), data_term_(nullptr)
{
}

__vpiTchkRecRem::~__vpiTchkRecRem()
{
      delete reference_term_;
      delete data_term_;
}

int __vpiTchkRecRem::vpi_get(int code)
{
      switch (code) {
          case vpiTchkType: return vpiRecrem;
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

vpiHandle __vpiTchkRecRem::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->reference_edge()), reference_,
                        reference_condition_, reference_condition_mode_);
            return reference_term_;
          case vpiTchkDataTerm:
            if (!data_term_ && data_)
                  data_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->data_edge()), data_,
                        data_condition_, data_condition_mode_);
            return data_term_;
          default: return nullptr;
      }
}

static void tchk_window_get_delays(vvp_fun_tchk_window* fun, __vpiScope* scope,
                                   p_vpi_delay delays)
{
      if (!delays || delays->no_of_delays != 2 || !delays->da) return;
      for (unsigned idx = 0; idx < 2; idx += 1) {
            int64_t value = fun->limit(idx);
            delays->da[idx].type = delays->time_type;
            if (delays->time_type == vpiScaledRealTime) {
                  delays->da[idx].real = value < 0
                        ? -vpip_time_to_scaled_real((vvp_time64_t)(-value), scope)
                        : vpip_time_to_scaled_real((vvp_time64_t)value, scope);
            } else if (delays->time_type == vpiSimTime) {
                  // An unsigned simulation time cannot carry a negative limit.
                  vvp_time64_t ticks = value < 0 ? 0 : (vvp_time64_t)value;
                  delays->da[idx].high = ticks >> 32;
                  delays->da[idx].low = ticks & 0xffffffff;
            }
      }
}

/* Either limit may be negative when given as a scaled real. A NaN slot keeps
 * the current limit, so an annotator can replace one limit of the pair
 * without a lossy round trip through a real value. */
static void tchk_window_put_delays(vvp_fun_tchk_window* fun, __vpiScope* scope,
                                   p_vpi_delay delays, const char* kind,
                                   const char* first, const char* second)
{
      if (!delays || delays->no_of_delays != 2 || !delays->da ||
          delays->mtm_flag || delays->append_flag || delays->pulsere_flag) return;
      int64_t values[2];
      for (unsigned idx = 0; idx < 2; idx += 1) {
            if (delays->time_type == vpiScaledRealTime) {
                  double value = delays->da[idx].real;
                  if (std::isnan(value)) {
                        values[idx] = fun->limit(idx);
                        continue;
                  }
                  vvp_time64_t ticks;
                  if (!vpip_tchk_delay_to_ticks(std::fabs(value), scope, ticks) ||
                      ticks > (vvp_time64_t)vvp_fun_tchk_window::max_limit) {
                        vpi_printf("VPI ERROR: invalid %s %s limit\n", kind,
                                   idx == 0 ? first : second);
                        return;
                  }
                  values[idx] = value < 0 ? -(int64_t)ticks : (int64_t)ticks;
            } else if (delays->time_type == vpiSimTime) {
                  vvp_time64_t ticks = ((vvp_time64_t) delays->da[idx].high << 32)
                                     | delays->da[idx].low;
                  if (ticks > (vvp_time64_t)vvp_fun_tchk_window::max_limit) return;
                  values[idx] = (int64_t)ticks;
            } else return;
      }
      // Both slots are valid before either one is written.
      fun->set_limits(values[0], values[1]);
}

void __vpiTchkRecRem::vpi_get_delays(p_vpi_delay delays)
{
      tchk_window_get_delays(fun_, scope_, delays);
}

void __vpiTchkRecRem::vpi_put_delays(p_vpi_delay delays)
{
      tchk_window_put_delays(fun_, scope_, delays, "RECREM", "recovery", "removal");
}


__vpiTchkSetupHold::__vpiTchkSetupHold(__vpiScope* scope, unsigned /*file_idx*/,
                                       unsigned lineno,
                                       vvp_fun_tchk_setuphold* fun)
: reference_(nullptr), data_(nullptr), notifier_(nullptr),
  reference_condition_(nullptr), data_condition_(nullptr),
  reference_condition_mode_(1), data_condition_mode_(1), scope_(scope),
  lineno_(lineno), fun_(fun),
  reference_term_(nullptr), data_term_(nullptr)
{
}

__vpiTchkSetupHold::~__vpiTchkSetupHold()
{
      delete reference_term_;
      delete data_term_;
}

int __vpiTchkSetupHold::vpi_get(int code)
{
      switch (code) {
          case vpiTchkType: return vpiSetupHold;
          case vpiLineNo: return lineno_;
          default: return vpiUndefined;
      }
}

vpiHandle __vpiTchkSetupHold::vpi_handle(int code)
{
      switch (code) {
          case vpiScope: return scope_;
          case vpiModule: return scope_;
          case vpiTchkNotifier: return notifier_;
          case vpiTchkRefTerm:
            if (!reference_term_ && reference_)
                  reference_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->reference_edge()), reference_,
                        reference_condition_, reference_condition_mode_);
            return reference_term_;
          case vpiTchkDataTerm:
            if (!data_term_ && data_)
                  data_term_ = new __vpiTchkRefTerm(
                        tchk_vpi_edge(fun_->data_edge()), data_,
                        data_condition_, data_condition_mode_);
            return data_term_;
          default: return nullptr;
      }
}

void __vpiTchkSetupHold::vpi_get_delays(p_vpi_delay delays)
{
      tchk_window_get_delays(fun_, scope_, delays);
}

void __vpiTchkSetupHold::vpi_put_delays(p_vpi_delay delays)
{
      tchk_window_put_delays(fun_, scope_, delays, "SETUPHOLD", "setup", "hold");
}

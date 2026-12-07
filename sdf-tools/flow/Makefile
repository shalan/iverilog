# Gate-level simulation with SDF timing, from RTL to a checked result.
#
#   make            synthesize, write the SDF file, simulate and check
#   make sta        timing report from OpenSTA for the same clock period
#   make sim-func   simulate the netlist without delays or timing checks
#   make clean
#
# Steps of "make":
#   1. lib_add_sdf_cond.py writes a copy of the liberty file with conditions
#      on the arcs that differ only in their sense (once per library).
#   2. yosys synthesizes the RTL; the netlist's top module is <TOP>_gl.
#   3. OpenSTA writes the SDF file from the new liberty file.
#   4. sdf_split_arcs.py adds the turn-off delays of tristate cells.
#   5. iverilog and vvp simulate the testbench with the SDF file.
#   6. The run fails on a timing violation, an SDF error, or a testbench
#      that does not print the pass line.
#
# iverilog and vvp must be the ones of this source tree: put their bin
# folder first on PATH, or set IVERILOG and VVP.
#
# Distributed under the terms of the GNU General Public License, version 2
# or later, like the rest of this source tree (see COPYING).

# ---- the design ------------------------------------------------------
TOP      ?= dut
RTL      ?= design/dut.v
TB       ?= design/tb.v
TB_TOP   ?= tb
CLOCK    ?= clk
PERIOD   ?= 10
# an SDC file to use in place of a clock of PERIOD on port CLOCK
SDC      ?=
# the testbench prints this line when its own checks pass
PASS     ?= TEST PASSED
# extra arguments, such as VVP_ARGS=+tchk_off_file=sync_flops.txt
IVFLAGS  ?=
VVP_ARGS ?=

# ---- the library -----------------------------------------------------
PDK_ROOT ?= $(HOME)/.ciel
PDK      ?= sky130A
SCL      ?= sky130_fd_sc_hd
CORNER   ?= tt_025C_1v80
# which value of the SDF triples to simulate with: min or max. OpenSTA
# writes no typical value.
DELAY    ?= max

# ---- tools -----------------------------------------------------------
YOSYS    ?= yosys
STA      ?= sta
IVERILOG ?= iverilog
VVP      ?= vvp
PYTHON   ?= python3

BUILD    ?= build

FLOW     := $(patsubst %/,%,$(dir $(lastword $(MAKEFILE_LIST))))
TOOLS    := $(FLOW)/..
LIBREF   := $(PDK_ROOT)/$(PDK)/libs.ref/$(SCL)
ORIG_LIB := $(LIBREF)/lib/$(SCL)__$(CORNER).lib
CELLS_V  := $(LIBREF)/verilog/$(SCL).v
PRIMS_V  := $(LIBREF)/verilog/primitives.v

LIB      := $(BUILD)/lib/$(SCL)__$(CORNER).lib
NETLIST  := $(BUILD)/$(TOP)_gl.v
SDF_STA  := $(BUILD)/$(TOP)_gl.sta.sdf
ARCS     := $(BUILD)/$(TOP)_gl.arcs
SDF      := $(BUILD)/$(TOP)_gl.sdf

STA_ENV   = FLOW_LIB=$(LIB) FLOW_NETLIST=$(NETLIST) FLOW_TOP=$(TOP)_gl \
            FLOW_CLOCK=$(CLOCK) FLOW_PERIOD=$(PERIOD) FLOW_SDC=$(SDC) \
            FLOW_TOOLS=$(TOOLS)
SIM_SRC   = $(TB) $(RTL) $(NETLIST) $(PRIMS_V) $(CELLS_V)

.PHONY: all sim sim-func sta lib synth sdf clean simulator-check
all: sim
lib: $(LIB)
synth: $(NETLIST)
sdf: $(SDF)

$(ORIG_LIB) $(CELLS_V) $(PRIMS_V):
	@echo "error: $@ not found; set PDK_ROOT, PDK, SCL and CORNER"; exit 1

# 1. liberty file with conditions
$(LIB): $(ORIG_LIB) $(CELLS_V)
	@mkdir -p $(BUILD)/lib
	@echo "[1] liberty file with conditions: $@"
	@$(PYTHON) $(TOOLS)/lib_add_sdf_cond.py -v $(CELLS_V) -o $(BUILD)/lib $(ORIG_LIB) > $(BUILD)/lib.log \
	  || { cat $(BUILD)/lib.log; rm -f $@; exit 1; }

# 2. synthesis
$(NETLIST): $(RTL) $(ORIG_LIB)
	@mkdir -p $(BUILD)
	@echo "[2] synthesis: $@"
	@$(YOSYS) -q -l $(BUILD)/synth.log -p "read_verilog $(RTL); synth -top $(TOP); \
	  dfflibmap -liberty $(ORIG_LIB); abc -liberty $(ORIG_LIB); opt_clean -purge; \
	  rename -top $(TOP)_gl; write_verilog -noattr -noexpr -nohex -nodec $@"

# 3. SDF from OpenSTA
$(SDF_STA): $(LIB) $(NETLIST) $(SDC) $(FLOW)/sta.tcl
	@echo "[3] SDF from OpenSTA: $@"
	@$(STA_ENV) FLOW_SDF=$@ FLOW_ARCS=$(ARCS) $(STA) -no_splash -exit $(FLOW)/sta.tcl > $(BUILD)/sdf.log 2>&1 \
	  || { cat $(BUILD)/sdf.log; rm -f $@; exit 1; }
	@if grep -q "^Error" $(BUILD)/sdf.log; then cat $(BUILD)/sdf.log; rm -f $@; exit 1; fi

# 4. tristate turn-off delays
$(SDF): $(SDF_STA)
	@echo "[4] tristate turn-off delays: $@"
	@$(PYTHON) $(TOOLS)/sdf_split_arcs.py $(SDF_STA) $(ARCS) $(CELLS_V) -o $@ > $(BUILD)/sdf_split.log \
	  || { cat $(BUILD)/sdf_split.log; rm -f $@; exit 1; }

# The simulator must apply the timing checks of a cell library. One that
# skips them simulates without complaint and checks nothing.
simulator-check:
	@mkdir -p $(BUILD)
	@$(IVERILOG) -g2012 -gspecify -s simcheck -o $(BUILD)/simcheck.vvp $(FLOW)/simcheck.v > $(BUILD)/simcheck.log 2>&1; \
	 $(VVP) -n $(BUILD)/simcheck.vvp >> $(BUILD)/simcheck.log 2>&1; \
	 if ! grep -q "^SIMULATOR OK" $(BUILD)/simcheck.log; then \
	   echo "error: $(IVERILOG) does not apply the timing checks of a cell library"; \
	   echo "(setuphold with conditions and a negative limit; see $(BUILD)/simcheck.log)."; \
	   echo "Use iverilog and vvp of this source tree: put their bin folder first on"; \
	   echo "PATH, or set IVERILOG and VVP."; exit 1; fi

# 5 and 6. simulation with timing, and the checks on its log
sim: simulator-check $(SDF) $(TB)
	@echo "[5] simulation with SDF, PERIOD=$(PERIOD), -T$(DELAY)"
	@$(IVERILOG) -g2012 -gspecify -ginterconnect -s $(TB_TOP) -T$(DELAY) \
	  -DSDF -DSDFFILE='"$(SDF)"' -DPERIOD=$(PERIOD) $(IVFLAGS) \
	  -o $(BUILD)/sim.vvp $(SIM_SRC) > $(BUILD)/compile.log 2>&1 \
	  || { cat $(BUILD)/compile.log; exit 1; }
	@$(VVP) -n $(BUILD)/sim.vvp $(VVP_ARGS) > $(BUILD)/sim.log 2>&1; echo "vvp exit status $$?" >> $(BUILD)/sim.log
	@v=`grep -c "^Timing violation" $(BUILD)/sim.log`; \
	 e=`grep -c "^SDF ERROR" $(BUILD)/sim.log`; \
	 w=`grep -c "^SDF WARNING" $(BUILD)/sim.log`; \
	 p=`grep -c "$(PASS)" $(BUILD)/sim.log`; \
	 grep -v "^Timing violation\|^SDF \|^vvp exit status" $(BUILD)/sim.log | tail -5; \
	 if [ $$v -gt 0 ]; then grep "^Timing violation" $(BUILD)/sim.log | head -5; fi; \
	 if [ $$e -gt 0 ]; then grep "^SDF ERROR" $(BUILD)/sim.log | head -5; fi; \
	 if [ $$w -gt 0 ]; then grep "^SDF WARNING" $(BUILD)/sim.log | head -5; fi; \
	 echo "timing violations: $$v, SDF errors: $$e, SDF warnings: $$w, pass line: $$p  (log: $(BUILD)/sim.log)"; \
	 if [ $$v -gt 0 ] || [ $$e -gt 0 ] || [ $$p -eq 0 ] || ! grep -q "^vvp exit status 0" $(BUILD)/sim.log; \
	 then echo "FAILED"; exit 1; else echo "PASSED"; fi

# the netlist alone: no delays, no timing checks
sim-func: $(NETLIST) $(TB)
	@echo "simulation without timing, PERIOD=$(PERIOD)"
	@$(IVERILOG) -g2012 -s $(TB_TOP) -DPERIOD=$(PERIOD) $(IVFLAGS) \
	  -o $(BUILD)/func.vvp $(SIM_SRC) > $(BUILD)/func_compile.log 2>&1 \
	  || { cat $(BUILD)/func_compile.log; exit 1; }
	@$(VVP) -n $(BUILD)/func.vvp $(VVP_ARGS) > $(BUILD)/func.log 2>&1; tail -3 $(BUILD)/func.log
	@grep -q "$(PASS)" $(BUILD)/func.log && echo "PASSED" || { echo "FAILED"; exit 1; }

sta: $(LIB) $(NETLIST)
	@$(STA_ENV) $(STA) -no_splash -exit $(FLOW)/sta.tcl

clean:
	rm -rf $(BUILD)

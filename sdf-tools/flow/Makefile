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
#   6. The run fails on a timing violation, an SDF error, a netlist that got
#      no delays, or a testbench that does not print the pass line.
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

.PHONY: all sim sim-func sta lib synth sdf clean simulator-check FORCE
.DELETE_ON_ERROR:
all: sim
lib: $(LIB)
synth: $(NETLIST)
sdf: $(SDF)

$(ORIG_LIB) $(CELLS_V) $(PRIMS_V):
	@echo "error: $@ not found; set PDK_ROOT, PDK, SCL and CORNER"; exit 1

# The settings a result was made with. These files change only when a setting
# does, and the results depend on them, so that "make CORNER=..." or another
# SDC file does not reuse the netlist or the SDF file of an earlier run.
SET_LIB   = $(ORIG_LIB) $(CELLS_V)
SET_SYNTH = $(YOSYS) $(TOP) $(RTL) $(ORIG_LIB)
SET_STA   = $(STA) $(TOP) $(CLOCK) $(PERIOD) $(SDC) $(LIB)

$(BUILD)/lib.set:   SETTINGS = $(SET_LIB)
$(BUILD)/synth.set: SETTINGS = $(SET_SYNTH)
$(BUILD)/sta.set:   SETTINGS = $(SET_STA)
$(BUILD)/lib.set $(BUILD)/synth.set $(BUILD)/sta.set: FORCE
	@mkdir -p $(BUILD)
	@echo '$(subst ','\'',$(SETTINGS))' | cmp -s - $@ || echo '$(subst ','\'',$(SETTINGS))' > $@

# 1. liberty file with conditions
$(LIB): $(ORIG_LIB) $(CELLS_V) $(BUILD)/lib.set $(TOOLS)/lib_add_sdf_cond.py $(TOOLS)/sdf_split_arcs.py
	@mkdir -p $(BUILD)/lib
	@echo "[1] liberty file with conditions: $@"
	@$(PYTHON) $(TOOLS)/lib_add_sdf_cond.py -v $(CELLS_V) -o $(BUILD)/lib $(ORIG_LIB) > $(BUILD)/lib.log 2>&1 \
	  || { cat $(BUILD)/lib.log; exit 1; }

# 2. synthesis. The hierarchy is flattened: the modules of the netlist would
# otherwise have the names of the RTL modules in the same testbench.
$(NETLIST): $(RTL) $(ORIG_LIB) $(BUILD)/synth.set
	@echo "[2] synthesis: $@"
	@$(YOSYS) -q -l $(BUILD)/synth.log -p "read_verilog $(RTL); synth -flatten -top $(TOP); \
	  dfflibmap -liberty $(ORIG_LIB); abc -liberty $(ORIG_LIB); opt_clean -purge; \
	  rename -top $(TOP)_gl; write_verilog -noattr -noexpr -nohex -nodec $@"

# 3 and 4. SDF from OpenSTA, tristate turn-off delays
$(SDF): $(LIB) $(NETLIST) $(SDC) $(BUILD)/sta.set $(FLOW)/sta.tcl $(TOOLS)/sta_arc_senses.tcl $(TOOLS)/sdf_split_arcs.py
	@echo "[3] SDF from OpenSTA: $(SDF_STA)"
	@$(STA_ENV) FLOW_SDF=$(SDF_STA) FLOW_ARCS=$(ARCS) $(STA) -no_splash -exit $(FLOW)/sta.tcl > $(BUILD)/sdf.log 2>&1 \
	  && ! grep -q "^Error" $(BUILD)/sdf.log || { cat $(BUILD)/sdf.log; exit 1; }
	@echo "[4] tristate turn-off delays: $@"
	@$(PYTHON) $(TOOLS)/sdf_split_arcs.py $(SDF_STA) $(ARCS) $(CELLS_V) -o $@ > $(BUILD)/sdf_split.log 2>&1 \
	  || { cat $(BUILD)/sdf_split.log; exit 1; }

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

# 5 and 6. simulation with timing, and the checks on its log (check_log.sh)
sim: simulator-check $(SDF) $(TB)
	@echo "[5] simulation with SDF, PERIOD=$(PERIOD), -T$(DELAY)"
	@$(IVERILOG) -g2012 -gspecify -ginterconnect -s $(TB_TOP) -T$(DELAY) \
	  -DSDF -DSDFFILE='"$(SDF)"' -DPERIOD=$(PERIOD) $(IVFLAGS) \
	  -o $(BUILD)/sim.vvp $(SIM_SRC) > $(BUILD)/compile.log 2>&1 \
	  || { cat $(BUILD)/compile.log; exit 1; }
	@$(VVP) -n $(BUILD)/sim.vvp $(VVP_ARGS) -sdf-summary > $(BUILD)/sim.log 2>&1; echo "vvp exit status $$?" >> $(BUILD)/sim.log
	@sh $(FLOW)/check_log.sh $(BUILD)/sim.log '$(subst ','\'',$(PASS))' sdf

# the netlist alone: no delays, no timing checks
sim-func: $(NETLIST) $(TB)
	@echo "simulation without timing, PERIOD=$(PERIOD)"
	@$(IVERILOG) -g2012 -s $(TB_TOP) -DPERIOD=$(PERIOD) $(IVFLAGS) \
	  -o $(BUILD)/func.vvp $(SIM_SRC) > $(BUILD)/func_compile.log 2>&1 \
	  || { cat $(BUILD)/func_compile.log; exit 1; }
	@$(VVP) -n $(BUILD)/func.vvp $(VVP_ARGS) > $(BUILD)/func.log 2>&1; echo "vvp exit status $$?" >> $(BUILD)/func.log
	@sh $(FLOW)/check_log.sh $(BUILD)/func.log '$(subst ','\'',$(PASS))'

sta: $(LIB) $(NETLIST) $(SDC)
	@$(STA_ENV) $(STA) -no_splash -exit $(FLOW)/sta.tcl > $(BUILD)/sta.log 2>&1; rc=$$?; cat $(BUILD)/sta.log; \
	 [ $$rc -eq 0 ] && ! grep -q "^Error" $(BUILD)/sta.log

clean:
	rm -rf $(BUILD)

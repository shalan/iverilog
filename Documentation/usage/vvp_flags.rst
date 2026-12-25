VVP Command Line Flags
======================

The vvp command is the simulation run-time engine. The command line for vvp
execution is first the options and flags, then the vvp input file, and finally
extended arguments. Typical usage looks like this::

  % vvp <flags> foo.vvp <extended arguments>

Options/Flags
-------------

These options/flags go before the path to the vvp-executable program. They
effect behavior of the vvp runtime engine, including preparation for
simulation.

* -i

  This flag causes all output to <stdout> to be unbuffered.

* -l<logfile>

  This flag specifies a logfile where all MCI <stdlog> output goes. Specify
  logfile as '-' to send log output to <stderr>. $display and friends send
  their output both to <stdout> and <stdlog>.

* -M<path>

  Add the directory path to the (VPI) module search path. Multiple "-M" flags
  are allowed, and the directories are added in the order that they are given
  on the command line.

  The string "-M-" is special, in that it doesn't add a directory to the
  path. It instead *removes* the compiled directory. This is generally used
  only for development of the vvp engine.

* -m<module>

  Name a VPI module that should be loaded. The vvp engine looks for the named
  module in the module search path, which includes the compiled in default
  directory and directories given by "-M" flags.

  NOTE: Starting with v11.0, the VPI modules to be loaded can be specified
  when you compile your design. This allows the compiler to automatically
  determine the return types of user-defined system functions. If specified at
  compile-time, there is no need to specify them again here.

* -n

  This flag makes $stop or a <Control\-C> a synonym for $finish. It can be
  used to give the program a more meaningful interface when running in a
  non-interactive environment.

* -N

  This flag does the same thing as "-n", but results in an exit code of 1
  if the stimulation calls $stop.  It can be used to indicate a simulation
  failure when running a testbench.

* -q

  Enable quiet mode. This suppresses all output to <stdout> sent via MCD
  bit 0 (e.g. all output from $display and friends). It does not affect
  output to the log file, nor does it affect output to <stdout> sent via
  the STDOUT file descriptor.

* -s

  $stop right away, in the beginning of the simulation. This kicks the
  vvp program into interactive debug mode.

* -v

  Show verbose progress while setting up or cleaning up the runtime
  engine. This also displays some performance information.

* -V

  Print the version of the runtime, and exit.

Extended Arguments
------------------

The extended arguments are available to the simulation runtime, especially
system tasks, system functions and any VPI/PLI code. Extended arguments that
start with a "+" character are left for use by the user via the $plus$flag and
$plus$value functions.

NOTE: The extended arguments must appear *after* the input file name on the
command line.

VCD/FST/LXT Arguments
^^^^^^^^^^^^^^^^^^^^^

If not otherwise specified, the vvp engine will by default use VCD formats to
support the $dumpvars system task. The flags described here can alter that
behavior.

* -none/-vcd-none/-vcd-off/-fst-none

  Disable trace output. The trace output will be stubbed so that no trace file
  is created and the cost of dumping is avoided. All off these options are
  synonyms for turning of dumping.

* -fst

  Generate FST format outputs instead of VCD format waveform dumps. This is
  the preferred output format if using GTKWave or Surfer for viewing waveforms.

* -lxt/-lxt2

  Generate LXT or LXT2format instead of VCD format waveform dumps. The LXT2
  format is more advanced.

* -dumpfile=<name>

  Set the default dumpfile. If unspecified, the default is "dump". This
  command line flag allows you do change it. If no suffix is specified,
  then the suffix will be chosen based on the dump type. In any case, the
  $dumpfile system task overrides this flag.

SDF Support
^^^^^^^^^^^

The Icarus Verilog support for SDF back-annotation can take some extended
arguments to control aspects of SDF support.

* -sdf-warn

  Print warnings during load of/annotation from an SDF file.

* -sdf-info

  Print interesting information about an SDF file while parsing it.

* -sdf-verbose

  Print warnings and info messages.

* -sdf-summary

  Print one line for every SDF file with the number of cells it named and of
  the delays and timing check limits it set. A file that was read but did not
  fit the design shows as zeros.

The delay entries of an SDF file are annotated as follows.

* IOPATH, COND and CONDELSE

  Module path delays, with 1, 2, 3, 6 or 12 values. A list of 4 or 5 values
  leaves out the last of 6, and one of 7 to 11 values the last of 12. An empty
  value ``()``, one that is left out and one without the number that ``-Tmin``,
  ``-Ttyp`` or ``-Tmax`` selects, such as ``(1::3)`` for ``-Ttyp``, keep the
  delay of their own transitions. The last kind is counted in one warning at
  the end of the file, since it can be every value of a file. A COND expression has
  to name the condition the specify block uses. It can be a scalar signal, a
  comparison of one with ``1'b0`` or ``1'b1``, and ``!``, ``~``, ``&&``,
  ``||``, ``&`` and ``|`` of those. ``!`` and ``~`` are taken as the same
  operator, and so are ``&&`` and ``&``, and ``||`` and ``|``; otherwise the
  expression has to be written the way the specify block writes it.
  RETAIN values are read and ignored.

  An IOPATH entry without COND sets every path between its two pins,
  conditional ones included. When a cell entry gives such an IOPATH twice
  for the same pins, the second one replaces the first. Static timing tools
  write files like that for cells with two timing arcs between the same
  pins (the two senses of an XOR input, for example) when the library does
  not name the arcs' conditions, and the result is that both arcs simulate
  with the delay of the last one. The annotator counts these entries in a
  warning at the end of the file and lists them with ``-sdf-warn``; the SDF
  file has to give the arcs as COND entries for them to be kept apart.

* INTERCONNECT and PORT

  Both need the design to be compiled with ``-ginterconnect``. PORT is the
  delay of a scalar input port from every source that drives it. An
  absolute PORT value replaces what earlier INTERCONNECT entries gave the
  same port, and an absolute INTERCONNECT value replaces an earlier PORT
  value for its own source. A port with several sources is an exception: when
  the INTERCONNECT value is below the PORT value, the delay stays at the
  latter, with a warning.

* DEVICE

  All module paths to the named output, or all module paths of the cell
  when no output is named. Cells that have no module paths are not
  annotated.

* ABSOLUTE and INCREMENT

  An INCREMENT value is added to the delay the object has at that point. A
  sum below zero acts as no delay. It still counts for later increments, and
  so do fractions of the time precision: 10, then -20, then 50 is 40.

* PATHPULSE, PATHPULSEPERCENT and ``((delay) (r-limit) (e-limit))``

  The pulse limits of a module path. A pulse on the path output that is
  shorter than the reject limit is removed, and one shorter than the error
  limit is shown as ``x``. Both limits default to the path delay, and a limit
  above the delay acts as the delay. The entries apply in the order of the
  file. An absolute delay without limits also replaces the limits that an
  earlier entry gave the path, by the default; ``((delay) () ())`` keeps them,
  and so does an INCREMENT. PATHPULSEPERCENT is a percentage of the delays that
  the path has once the whole file is read, unless a later entry gives other
  limits. Pulse limits on a path to a whole vector and on INTERCONNECT and PORT
  values are ignored.

The timing check entries SETUP, HOLD, SETUPHOLD, RECOVERY, REMOVAL, RECREM,
WIDTH, PERIOD, SKEW, BIDIRECTSKEW and NOCHANGE set the limits of the matching
specify timing checks. SKEW matches ``$skew`` and ``$timeskew``, BIDIRECTSKEW
``$fullskew`` and NOCHANGE ``$nochange``. A port without an index matches
every bit of a vector terminal, and ``name[index]`` one bit. The SCOND and
CCOND qualifiers are ignored, and their limits are used without them.

The path of an INSTANCE can lead through generate blocks. Characters such as
the brackets of ``gen[0]`` have to be escaped there: ``gen\[0\]/u1``.

Entries that are not supported (NETDELAY, TIMINGENV, LABEL, a COND expression
of another form) and entries, header items and cells with a syntax error are
skipped one at a time, and annotation goes on with the next one.
Syntax errors are always reported. Unsupported entries are counted in one
warning at the end of the file and listed individually with ``-sdf-warn``.

Timing Checks
^^^^^^^^^^^^^

Designs compiled with ``-gspecify`` run their specify timing checks. These
arguments, given after the vvp file name like other extended arguments,
control them at run time without recompiling.

* +notimingchecks

  Turn off all timing checks: no violation is reported and no notifier is
  toggled. Path delays, including SDF back-annotated ones, are unaffected,
  and so are the delayed terminals of ``$setuphold`` and ``$recrem``.

* +no_notifier

  Report violations but do not toggle notifiers, so that a violation does
  not turn cell outputs to X.

* +tchk_off=<scope>

  Turn off the timing checks in the named instance and everything below it.
  The name is a full hierarchical name such as ``tb.dut.u_sync.ff0``. This
  is the usual treatment for the first stage of a synchronizer. An escaped
  name can be written as in Verilog, with the backslash and the blank after it,
  or without the two. The argument can be repeated. A name that is not in the
  design gives a warning.

* +tchk_off_file=<file>

  Read instance names for ``+tchk_off`` from a file, one per line. Blank
  lines are ignored, and so is text after a ``#`` at the start of a line or
  after a blank.

Environment Variables
---------------------

The vvp program pays attention to certain environment variables.

* IVERILOG_DUMPER

# Polaris output (C++ / Qt)

## Landing area, distribution and names (specification 1.367)

- With at least one zone in `area.zones`: `result.txt` (Single: Area and Area Margin of each landing; Grid: a table of
  speeds and directions; Monte Carlo: the share inside with its Wilson 95 % interval), `landing_point.csv`
  (`inside_area`, `area_margin[m]`), Monte Carlo `cases.csv` (`<branch>_landing_inside_area`,
  `<branch>_landing_area_margin_m`), Grid `multi_summary.csv` (`<branch>_landing_inside_area[-]`,
  `<branch>_landing_area_margin[m]`), and the outlines in the landing maps and KML files. Without zones nothing changes.
- `result.txt` of a Monte Carlo run names the distribution. Its tables use `ballistic` / `parachute` for the branches.

## Contract 4.0 (specification 1.303)

Flight calculations are unchanged. Statements below that conflict with this section are historical.

- Units: acceleration only in m/s^2, dynamic pressure only in Pa. 57 columns and 10 TXT identifiers were
  renamed (`renamed_columns`, `renamed_identifiers` in the schema); saved custom outputs are migrated when
  states, history and custom jobs are read.
- Missing values: no cell is blank. A value that cannot be obtained (feature off, interval outside the
  trajectory, undefined quantity) is `N/A` in CSV and TXT and in PNG legends; an Events cell without an
  event is `-`. Custom outputs accept every column for every trajectory regardless of the feature switches;
  an unavailable trajectory writes one `N/A` row. Standard logs write only the calculated columns
  (`scope_log_columns`); payload engine columns appear only with payload propulsion.
- Logs: event rows are written at the exact event time with the suffix `(X+0.000 s)`. Numbers use the
  shortest form that round-trips. Added `specific_force_body_*`, `alpha_total`, `aero_drag`, `canopy_drag`.
- Added files: events.csv, summary.csv, LandingMap.png, WindProfile.png and payload attitude, angle-of-attack
  and body-acceleration plots (with compare_*). landing_point.csv covers every branch.
- Removed files: ECI/ECEF plots, PayloadAltitudeTime.png, payload_landing_point.csv, grid_conditions.txt and
  the Grid matrix CSVs.
- Time plots start at liftoff (payload: separation, parachute plots: deployment) and mark events.
- Grid has no nominal flight; results are minimum/maximum values and their conditions.
- cases.csv holds sampled inputs only (no JSON or paths); convergence.csv has no text columns; landing KML
  ExtendedData holds inclusion and counts. montecarlo_comparison.csv has no job_id or uncertainty JSON.

## Earlier contracts

Payload output (contract 3.87): component-based payloads expose
the same rigid-flight quantities as the parent in their CSV and custom outputs.
Payload recovery retains 13 states; its canopy drag acts at the component CG.
The parent's optional detailed canopy/line recovery uses 19 states.
Ignition is allowed only after physical separation. Without the corresponding SIL
control, zero configured delay means immediate ignition. An enabled SIL ignition
channel replaces the timer; the independent payload controller takes priority over
the parent channel when enabled. A missing command does not fall back to the timer.
Payload ignition, burnout and ballistic/recovery apogees have separate events.
Saved case inputs archive the common parent and separate payload aerodynamic curves,
as well as the payload thrust curve, so their file references can be replayed.
Model/curve reload, full payload CSV, PNG and custom quantities were checked with the native output pipeline.
The existing GUI import/save scope is retained: calculation/output/uncertainty settings are not restored by ordinary settings import.

`Output/writer.cpp` owns standard/custom output and dense sampling,
`Output/custom_text.cpp` validates/evaluates TXT expressions, `Output/aggregate.cpp`
produces collection statistics and plots, and `Output/animation.cpp` writes .blend.
Physical evaluation remains in Simulation C++. No Python or Blender subprocess
is needed to generate output. Canonical names, units and ordering are in
`Native/data/application_schema.json` (contract 4.0).

Input CSV/model paths share one resolver across the GUI, calculation and saved
case reload. Surrounding double quotes and home-relative paths are accepted;
relative case paths resolve against the state file's directory.
Output naming and exclusive directory reservation belong to `Output/writer.cpp`,
and are shared by simulation and design exports.

Custom job names reserve `result.txt` and `debug_log.txt` for parent output.
Deferred child output keeps its input and comparison storage alive during failure
recovery, including a later job's SIL compilation failure. A rejected existing job
directory is never marked as an acquired output directory. Ordinary create-only
writers continue to refuse overwriting existing files.
EGM96 resource replacement is committed only after integrity verification; a
rejected replacement leaves the previous verified height-conversion cache intact.

SIL artifacts are written only when at least one SIL program is enabled and the SIL
output is selected. `out.content.single.sil`, `out.content.grid.sil`, `out.content.montecarlo.sil` and `out.content.custom.sil` are independent startup/history output
preferences, shown beside `input` in Single/Grid/Monte Carlo and in Custom's input
row. Minimum/Standard/Full presets select SIL; as with other content toggles,
individual selection is available under Custom. `output.file_map` and preset
lists use the marker `SIL`; `selected_files()` removes this marker before calling
ordinary writers. `sil_output_selected()` applies the preset and parent Custom
output permission. Turning output off does not turn off flight-program execution.

SIL reports list, for every enabled program, command and applied times, the program files and the wiring used.

Artifacts are grouped under the run's `SIL/` directory:

    SIL/sil_result.txt
    SIL/control_log.csv
    SIL/<program name>/serial_log.txt
    SIL/<program name>/flight_001.csv

The CSV names/content are generated by the sketch, rather than reconstructed by
Polaris. Each enabled program has its own folder; programs of the same name get a
number. Collections use
`case_0001/SIL/...`, including a condition-specific `sil_result.txt`; reused
equivalent flights copy the same program artifacts and identify the source
session in each logical case's report. No aggregate SIL directory/report is
created at the collection root. Nominal and sensitivity flights, when needed,
use `nominal/SIL/...` and `sensitivity/<parameter>/<level>/<delta>/SIL/...`.
Custom follows the child mode: `<job>/SIL/...` for Single and
`<job>/case_0001/SIL/...` for Grid/Monte Carlo. It creates no aggregate SIL
directory or SIL report at the Custom root. The parent output selection also gates
per-job overrides. The job directory is created even when only SIL output is
selected. A job named SIL is allowed. Collection results expose `sil_report_files`
relative to the collection directory; each case's `sil_report_file` uses that same
base. Collection `sil_files` also uses this base. Single retains its existing
`sil_report_file` and SIL-relative `sil_files`. With either feature or output disabled, no SIL artifact
directory/report/CSV is created. Other selected output remains independent.

At shutdown the child process transfers its virtual SD file archive over the
binary protocol, including files still open in the sketch. CSV BOMs, bytes and
line endings are retained. Relative SD paths, including nested UTF-8 names, map
under the session directory. Paths escaping that directory, Windows device names,
case-insensitive collisions and reserved sil_result.txt/serial_log.txt names are
rejected. Each virtual SD file is limited to 16 MiB, and a flight's virtual SD to
64 MiB / 512 files. Temporary files live with the program's temporary build and
are removed after use. When output is off SD operations still update virtual
memory for the program's own logic, but files are not transferred or exported.

A responsive program's existing files are also recovered on cancellation,
including Custom jobs calculated before output was cancelled. A program crash or
unresponsive process can prevent archive retrieval; the error is reported.
Binary files are exported without text conversion. File creation uses exclusive
create; ordinary failure does not overwrite prior output. This is not power-loss
atomicity. The canonical directory and report name are `output.sil_directory` and
`output.sil_result_file`.

`sil_result.txt` contains status, program execution and sample counts, settings,
source SHA-256, effective main/second deployment modes and requested/applied deployment times. Program serial text is in
serial_log.txt. Compiler diagnostics are retained in actual failure messages;
successful output contains no compiler transcript or adapter implementation prose.
The SIL execution tab and always-visible page descriptions are removed. Ordinary
simulation/design reports and design drawings omit implementation footers while
retaining results, units, input-dependent warnings and errors. Debug logs remain
controlled by the explicit developer-mode setting.

SIL runs unmodified Arduino code as separate processes. The
wiring of each program selects the sensors, pins and events (see Simulation/SIL.md).
Compilation runs on simulation start with a visible sil_compile phase; verified
unchanged code is reused. Programs are stored in sil.codes; sil.active holds the enabled
ones, is part of saved conditions and is available as a Custom job override. Custom parent
SIL output is inherited by children by default; explicit job output overrides can disable
it. Parent OFF always prevents SIL artifact export.

out.custom_compare_outputs stores filename-to-boolean selections for dynamic
compare_<custom PNG> outputs. Their switches live in Custom's SingleComparison /
Custom Output section, use the Single custom PNG definitions, and start OFF.
Selection is independent of ordinary presets and the Single enabled flags.
Two or more applicable Single results are combined using the shared custom-plot
sampler, X/left/right labels, units, series, intervals and legend settings.
Renamed/deleted definitions update the list; TXT/CSV are excluded. Standard
comparisons retain their behavior. Result/debug switches share one row. A SIL build failure uses failure_category=sil_compile and immediately stops the Custom run, retaining already completed jobs and skipping later jobs.
An event listed in the outputs of an enabled program happens only on the program's command,
after Custom job overrides are applied. Other events use their selected settings. An event
whose part is disabled is an input error. There is no automatic apogee/timer/altitude
fallback if the program sends no command.
GUI and Custom deployment selectors offer only ordinary modes. Selections remain editable
and unchanged; execution derives SIL modes from its start-time settings and output flags.
Jobs without an enabled program retain their selected deployment settings. Input snapshots retain ordinary selections in state
and record effective modes separately in top-level deployment_modes (input contract 1.8).
Result reports and SIL reports record the effective deployment modes; Custom summaries
include each job's modes. No-command SIL runs retain the sil_no_command reason.
Existing CdS/inflation/recovery dynamics
remain the physical model. Sensor feedback follows recovery after deployment;
Hard remains the no-canopy comparison. IMU position is CG and axes match BODY.
MCU timing, bus failures, sensor filters and SFLP fusion are not reproduced.

Resource JSON is immutable and shared within a process. Grid CSV/KML lookup and
overview plots index records by wind speed/direction; the original first/last
matching-record rules and failed/missing cells are retained. Collection statistics
are shared between the returned result and selected output files. These changes
preserve the output contract and do not change flight calculations.

Within a Grid/Monte Carlo collection, identical source-curve text in pending case
input snapshots shares immutable QString storage. The lookup retains at most 16
distinct texts and 32 MiB of UTF-16 data, and is released with that collection.
Each case still writes its own source files and state.json; state.json is not
interned, and serialization, precision and filenames are unchanged.

Each output context reuses resolved column definitions and default graph time
grids. Grid retention is limited to five trajectories and 65,536 doubles each
(2.5 MiB of sample values); interval-specific and larger grids are not retained.
CSV rows append directly into a reserved string while preserving the existing
17-digit numeric formatting, quoting and column order.

For Grid range KML, only a complete, evenly spaced 360-degree direction sweep
closes its line. Partial sweeps remain open. Collection landing KML is omitted
when that branch has no valid landing point. Grid reference CSV is omitted when
its parachute or payload branch is disabled; enabled branches still show missing
case values. The optional second-parachute time table requires both parachute
switches. This does not alter the computed trajectories.

Custom TXT/CSV/PNG filenames are checked against every built-in output name and
`debug_log.txt` in both the editor and writer. Duplicate custom names and invalid
specifications are rejected before the writer starts creating files.

## Inline TXT editing

The custom TXT body is the only editing surface. Its right-hand panel's insertion dropdown
uses the shared searchable/categorized choice control; browsing and searching do
not change the body. Selecting a value/function inserts directly at the caret or
selection, then selects the first missing nested argument and remaining arguments.
For example, choose hard.airspeed and then apogee to compose
`<<hard.airspeed[apogee]>>`; a series chosen for a value is inserted as `X[?]` and
the time slot is selected next. A time slot offers the time literal, the events,
and Functions > Minimum/Maximum (`max[?]`, the time of the extremum) only.

Times (specification 1.268; the long forms stay valid and evaluate identically):
- `X[T]` samples series X at time T. T is an event name, a number of seconds, a
  numeric time expression, or an extremum (`X[max[Y,...]]` samples X at the time
  where Y is largest). `hard.airspeed[launch_clear]` equals
  `hard.airspeed[time[launch_clear]]`; `hard.altitude[max[hard.dynamic_pressure]]`
  equals `hard.altitude[time[max[hard.dynamic_pressure]]]`.
- Wherever a time is expected (the bracket of a sample and the bounds of
  min/max), a bare event name or extremum stands for its time:
  `max[abs[hard.alpha],launch_clear,simulation_end]`. An extremum inside
  arithmetic (`X[max[Y]+1]`) is still its value.
- `time[...]` remains for printing a time itself (`time[apogee]`,
  `time[max[hard.alpha]]`).
- There is no `@` form.

Click a function in the body or its contextual path to edit its named arguments.
Choices respect series, event and numeric argument types. Numeric edits preserve
raw intermediate text and precision; Enter finishes the field. A range adds/removes
both extremum bounds, and the time input slot remains reserved when a non-literal
is selected. Fixed decimal formatting uses the top-level fixed function, edited
through the same body and named arguments; there is no separate display-settings
row. Body and helper edits share Ctrl+Z/Ctrl+Y history.

The footer shares one message field to the left of Save/Cancel for expression
status, validation errors and PNG/CSV warnings. It does not reserve a separate
message row above the buttons. Save errors remain visible until an edit or
format change; a delayed helper refresh cannot replace them. TXT syntax failures
use the expression error mapping instead of a generic filename warning, and a
missing closing square bracket is reported explicitly.

The insertion role is visible and is resolved from the parent argument even when
the caret is on a nested call name. Standalone TXT values allow text/booleans;
numeric operands offer numeric values/functions; times offer literal seconds,
event-time shortcuts and time, without input parameters; time's argument offers
events and series min/max; series offer quantities and abs; digits offer integer
entry only. Call-name completion preserves arity and callable shape. It does not
turn a bare series into a sampled series merely by retaining existing brackets.

Input parameters follow settings-schema page/section categories and the shared
page titles, with duplicate adjacent titles omitted. Functions precede other
categories and matching search results. There is no generic Number choice;
numeric operands and digits use direct input fields. The Time choice for literal
seconds remains available. Contextual type restrictions are unchanged.

Trajectory time series are omitted from TXT choices. In the same valid trajectory,
`hard.time[T]` reads T back; use `time[max[abs[hard.alpha]]]` directly for the
time of that extremum. Existing written expressions remain evaluable. A general
cross-scope time sample can be unavailable outside that scope, so arbitrary saved
expressions are not rewritten. CSV/PNG time columns remain available.

The sidebar has a bounded width and no scroll area; category menus use their
natural width. Numeric-capable argument rows reserve their numeric field space;
time fields use a compact ten-character width and scroll internally for long values.
New samples and explicit literal-time selections start at 0 seconds, reflected in
the source as well as the field. Empty text during editing remains empty.
The TXT body does not wrap long lines and has a horizontal scrollbar as needed.
Closing/hiding/disabling the owner, application deactivation and hiding the root
menu close every submenu, including independent native popup windows.
Leaving a submenu path closes its unused branches after 220 ms; leaving the
owner and every visible menu closes the root as well. Editable and noneditable
choices share this behavior. Click-opened workflow menus also close on leaving.
Native Qt keyboard
navigation opens submenus without creating an independent popup chain. Forwarded
keys and IME events cannot be forwarded again when an ignored event bubbles back.
Empty search lists consume navigation keys. Popup rebuilding is deferred until
event dispatch completes, and model/body changes close obsolete menus first.

The insertion UI provides min/max of a single series, including optional time
bounds. It does not offer multiple-number min/max, comparisons or conditional
comparisons. Handwritten numeric min/max remain valid and are not treated as
series time bounds by the editor. The expression grammar is unchanged.
Incomplete tags, type errors, negative literal times and reversed literal ranges
cannot be saved. Syntax colors, delimiter matching, error underlines and completion
use the same expression inspector and typed parser. Editing does not run flight
calculations. There is no separate expression dialog, Apply button or abs toggle.

Events use a single flight-ordered menu defined by `text_events`, without trajectory
subcategories. It includes simulation start/end, ignition, liftoff, lug/launcher
clear, burnout, ballistic apogee, recovery apogee, deployment/full opening of both
body parachutes, payload separation and parachute deployment/full opening, and
the four branch landings. Time slots offer the event names themselves
(`launch_clear`), which stand for their times.
Previously written scoped event expressions are still understood. All event
times are ignition-relative; missing events return N/A and zero seconds is valid.
`time[soft_landing]` retrieves recovery contact even if the solver records
HARD_LANDING with source=parachute; `time[hard_landing]` excludes that source.
This event lookup correction is output contract 3.44; flight calculations and
recorded solver events are unchanged. The apogee choice explains the ballistic
counterfactual definition in its tooltip.

Function tooltips show syntax only, with optional bounded forms for series extrema.
Other TXT choice tooltips show their identifier or sampling syntax. The shared
menu, source completion and source hover use these formats, without examples or
constraint explanations. Validation messages remain available for invalid input.

## Memory buffers and destination writes

TXT/CSV/JSON/KML, PNG, and native animation output are assembled in memory and
written directly to the final filename through shared output helpers. PNG encoding
and header/dimension validation precede file creation; saving does not reread and
decode the just-written image. Animation output uses a 512 MiB serialization budget
and shares the validated native template within the process. Design export and
Custom comparisons use the same image/byte writers. Custom Single state.json is
assembled once with its final input-profile references.

Runtime output does not create staging files, QSaveFile sidecars, or disk-backed
map-cache temporary files. Windows output creation is exclusive, so an existing
file cannot be overwritten by a competing writer. User data files are replaced through a temporary
file beside them, so an interrupted write keeps the previous file.
An output batch can contain completed files when a later file fails.

Parsed input CSV rows are shared read-only (32 MiB / 16 retained files), identified
by canonical path, size, and last-write time. Changes invalidate the entry; failures
are not cached, and cancellation is checked even on a hit. Editing a file while
preserving both its size and timestamp is outside this invalidation contract.
Overlapping simulation environments share up to 64 decoded terrain tiles per cache
root. GUI map images use a separate 50 MiB memory LRU for the process lifetime;
restarting the app can download map images again. Persistent GSI elevation files
remain validated cache data written directly to their final paths.

Single・ケース別の`result.txt`は既存の要約に加え、`Events`一覧を出力する。
各行は`    0.000 s | IGNITION`形式（時刻欄は最低9文字、秒・小数3桁）とし、
点火を0秒とするCoreのイベント時刻・順番・コードをそのまま用いる。同時刻のイベントも省略しない。
記録のないイベントは補わず、一覧が空の場合は`None`と表示する。標準のイベント一覧は
`result.txt`へ集約し、個別の詳細イベントログは生成しない。Native結果JSONは発生元・診断詳細・
倍精度時刻を、軌道CSVのEvents列は正確なX+時刻を引き続き保持する。

## Custom execution

Custom calculates existing Single/Grid/Monte Carlo jobs in registration order, then
writes all child files, comparisons, and merged landing files in a final output phase.
Single trajectories and collection case text are retained until that phase; flights are
not rerun. With developer mode off, parent and child directories are created only
after calculation completes and output begins. With developer mode on, the parent
directory and debug_log.txt are created before preparation, and each child log is
created when that job starts. Progress, simulation phase/time, case diagnostics,
errors and cancellation are flushed while calculation runs; ordinary outputs still
wait for the final output phase. Cancellation before output discards pending tasks,
leaving only developer logs when enabled and no output directory otherwise.
A selected result.txt can report failure/cancellation once output has begun. Individual writes keep
their existing validation and error handling; the batch is not an atomic transaction.
The parent
directory follows existing name/date/mode options (for example custom_TEST), with
each job's registered name as a direct child directory. Each child retains its
mode's normal selected outputs. Input snapshots are controlled by each mode's input
switch, including Custom children. No files are forced when the switch is off.
See the Input snapshots section below.

Each job can store an `override_output` boolean and an `output_settings` object.
With the flag off or absent, it inherits output settings at execution time; an
enabled job applies its saved output settings after physical input overrides.
The editor shares the normal file groups and custom-output list. It shows common
files and only the selected mode's files; case-file switches belong to Grid/Monte
Carlo. An enabled override always uses Custom, without preset, interval or animation
detail controls. Interval, animation models, manual scale/XYZ angles and FPS follow global settings.
Removed values in an existing draft are dropped during normalization. Switching the
flag off retains file choices. Inactive modes' file drafts remain editable after
switching back, but cannot enable hidden files during execution. User-defined
TXT/CSV/PNG output is available for Single. Only schema-defined file toggles and
custom-output definitions are stored; directory/name/timestamp and parent Custom
aggregate selections cannot be overridden. Boolean types and custom filename
uniqueness are checked before running.
Parent comparison capture is independent of whether the child saves any files.

The Custom output section below Monte Carlo contains 41 individually
selectable standard Single comparison graphs,
four branch-specific landing CSV/KML pairs, and Monte Carlo comparison CSV/PNG.
The shared result.txt is enabled in Minimum, Standard and Full, alongside the
Custom landing CSVs and MC comparison CSV in Minimum;
Standard/Full additionally include the MC comparison PNG, range KMLs and mirror the regular
Single Standard/Full graph lists. User-defined PNG comparisons are independently
selected in out.custom_compare_outputs (default OFF), rather than selected by
ordinary presets or Single enabled flags. TXT/CSV are not parent comparison graphs. These comparison
choices are independent of graph saving in each Single child directory. No
conditions.csv is produced. Detailed recovery comparisons use the same applicability
check as Single: jobs with parachute detailed settings off do not contribute.
At least two applicable Single jobs are required to produce each comparison.

The parent result.txt records overall status, each job's result, the original signed input,
applied values and position references,
sampling seed where applicable, output names, warnings and errors. Single graph
comparisons are re-rendered from numeric series under compare_<original name>.png.
Standard 2D and 3D trajectories are supported. All enabled
Single jobs contribute; legacy aggregate:false flags are ignored. A graph requires
two applicable jobs.
Each trajectory retains ignition-relative time and its own valid range.

Grid integration uses all enabled Grid jobs, including legacy aggregate:false jobs. The files are ballistic_landing_point.csv,
parachute_landing_point.csv, payload_ballistic_landing_point.csv, payload_parachute_landing_point.csv,
and ballistic_landing_range.kml, parachute_landing_range.kml, payload_ballistic_landing_range.kml,
payload_parachute_landing_range.kml. Existing output-selection setting keys are retained.
CSV columns consist of the ordered union of overridden
physical inputs, then vel,der,lat,lng. launch.elevation uses elevation and
launch.azimuth uses azimuth; other input columns retain their unambiguous schema key.
Each row follows that exact header order; iterating JSON object keys would
misplace values when an override name sorts differently from its display column.
A position override adds its corresponding *_base column immediately after the
numeric column, including jobs that inherit that reference. GUI rows combine the
value and reference, while exported machine columns retain both inputs.
Grid wind ranges are represented by each case's vel/der, not min/max/step columns.
Values are the effective absolute inputs, including jobs that inherit that input.
Angles are degrees, wind speed m/s, coordinates WGS84 degrees. No altitude or job-ID
column is added. Rows follow job order and then the existing speed/direction case order;
coincident points are retained. KML contains one job Folder with wind-speed
LineString placemarks, condition ExtendedData, a distinct line color per job,
longitude-first coordinates and clampToGround. Points are connected in wind-direction
order. Duplicate 0/360-degree directions are merged only in KML. Complete circular
sweeps close their outlines; partial sweeps retain open ends. A single direction
uses two identical line vertices, with no invented area or point marker. These
lines connect the sampled cases; they are not confidence regions or a physical
guarantee between samples.

Trajectory KML retains absolute (sea-level) heights. When a height datum was used by
the simulation, export converts ellipsoid heights with the bundled EGM96 grid.
Without a datum, the existing calculation fallback uses input orthometric heights
directly; KML retains those heights instead of subtracting a geoid offset only at
export. ExtendedData/height_reference records which path was used. Longitude,
latitude, CSV, summaries and the physical calculation are unchanged. A negative
physical height is not clamped merely to improve visibility. Grid range outlines
remain clampToGround, so compare their vertices with the trajectory landing point,
not an intermediate point on the flight path.

The common 2D renderer places the top frame at 20 px instead of 60 px. Without a
right axis the right margin is 16 px or the half-width of the widest X tick plus
4 px, whichever is larger. Right-axis ticks and labels retain their necessary space.
Standard, user-defined and Custom comparison plots share this layout. The existing
3D tight crop is maintained.

Inactive branches are reported as not applicable. A selected branch with failed
cases or missing/non-finite landing data is incomplete and its CSV/KML is not
published under the final name. Independent jobs still finish; result.txt records
overall failure. Cancellation stops subsequent jobs. Output files are generated in
memory and written directly; existing result directories use the usual suffix scheme.

## Text reports

With 空力モデル「形状」, `result.txt` adds the coefficients calculated from the shape at Mach 0.3 (Cd, and per
direction CP, CNa, Cmq, Cnr) for the vehicle and the payload, and warns when the flight exceeds Mach 0.9.
`cp[mm]`, `static_stability[%]`, `cg_cp.png` and `static_stability.png` use the least stable direction. TVC and fin angles are not columns of the
logs or custom outputs; with SIL output they are written to `SIL/control_log.csv`. Without a payload every
`input.payload.*` identifier except `input.payload.enabled` is N/A.

`result.txt` groups run/environment, flight maxima/apogee/landing, launcher clear,
recovery/payload and warnings under English headings. Labels are aligned; values
use units and three decimal places (coordinates eight). Zero is valid; unavailable
events use N/A. Flight duration uses SIMULATION_END across all branches. Run metadata
records an execution identifier, UTC start/completion and measured wall calculation duration
(flight integration, optional sampled logs and continuous summary; excludes input
resolution and file output). Magnetic azimuth, wind direction reference/declination
and terrain provider/URL restore the fields in the retired Python writer.
Collection reports use the same nominal-flight summary plus readable statistics,
estimation intervals and failed cases. CSV precision is retained;
contract 3.71 appends the statistical/status fields documented below. Text reports
are for reading, not a stable machine parsing format.
Standard result.txt ends with its result/warning sections and does not append a
Definitions glossary. Removing that glossary is output contract 3.55; result values,
events, case reports, CSV/JSON schemas and numerical calculations are unchanged.

Ascent Max Q, Ascent Max Airspeed and Ascent Max Mach exclude launcher motion
and descent: they cover the vehicle ascent phase after rail release until apogee
or earlier termination. Full-flight curves can exceed these ascent maxima during
descent. Altitudes use WGS84 ellipsoid h. Downrange is the horizontal distance
from the launch point for every trajectory, vehicle and payload alike.
Machine summary keys remain unchanged; their interval/reference metadata is explicit.
Vector plot labels distinguish BODY, ECI, ECEF and NED, air-relative, ground-relative
and inertial velocities, and gravity-inclusive inertial accelerations.

Axes use concise quantity/unit labels: Altitude [m], Position [m], Velocity [m/s],
Air velocity [m/s], and Acceleration [m/s²]. Reference-datum prose and frame names
are omitted from axes; component legends retain BODY/ECI/ECEF or North/East/Down.
CG/CP legends retain their tail reference. 3D axes are East [m], North [m], and
Altitude [m]. Grid landing axes use East [m]/North [m], while MC distribution and
sensitivity figures use readable quantity names instead of internal identifiers.
CSV columns, numeric values, altitude conversion and TXT reference definitions
are unchanged. User-authored custom axis labels remain as entered.

The GUI and output share one definition of all nine Minimum/Standard/Full mode presets. Minimum retains results, inputs and landing evidence; Standard adds routine
plots/tables and applicable branches; Full adds diagnostics (and Single animation).
Standard and Minimum do not generate .blend. Single presets no longer contain a
separate detailed event text file because the readable event list is in result.txt.
Unavailable recovery/payload outputs are skipped, rather than fabricated.

`result.txt` preserves solver event order, including simultaneous events, and shows
times rounded to milliseconds. Machine consumers use the Native result JSON or the
CSV Events column when more precision or event diagnostics are required. Report
creation does not re-integrate the trajectory or evaluate a second detailed event report.

TXT insertion groups airspeed (body components where available, plus magnitude)
under Motion alongside ground velocity and acceleration. Identifiers and units
are unchanged; no body velocity components are invented for six-state recovery.

Velocity kinds and coordinate frames are distinct. AirVelocity.png shows air-relative
velocity in BODY; Acceleration_BODY.png shows inertial CG acceleration projected
into BODY, including gravity. BODY-Z is longitudinal; BODY-X and BODY-Y are transverse.
BODY-Z is not local vertical except when the nose is vertical. Differentiating BODY air-velocity components also requires frame
rotation and the change in atmospheric velocity sampled along the vehicle path.
It is not a direct derivative check of the plotted BODY acceleration. ECI velocity
and ECI acceleration are the direct inertial-frame comparison. See ../README.md
for current limitations.

## Trajectories and CSV

Hard/Soft and payload Hard/Soft remain separate. Recovery impact classified as
HARD_LANDING still belongs to Soft. Six-state recovery data has no quaternion,
angular velocity or other rigid-body-only quantities. The editor disables these
selections and the writer rejects unavailable quantities. Inactive recovery and
payload branches are skipped rather than replaced by a different trajectory.

Trajectory CSV uses global ticks t_k=k*output_step from ignition, with no branch-relative time reset. launcher_log.csv is retired, including its GUI toggle and preset entries. Hard/Soft start at ignition and contain the launcher portion. Both payload logs begin at the first tick at or after separation. Payload Soft uses the payload ballistic branch before opening and the recovery branch thereafter; its physical solver branch still begins at opening. A trajectory end between two ticks is written on the next tick, which holds the state at the end; boundaries within floating-point roundoff are snapped. Events retain exact X+ timestamps inside the Events cell: they are grouped on the first row at or after the event. Event time and sampled state time are separate. Column order follows metadata/GUI categories: Events, time,
position, velocity, and the remaining quantities. Values use 17-digit round-trip
formatting; missing quantities use N/A. Input-profile knots, events, landing
summaries and aggregate tables do not use the trajectory tick rule.

Payload plots, custom series and trajectory KML use the same separation-to-landing
output range. Payload 3D plots omit the former parent-flight prefix. Undefined
rigid-body quantities remain N/A/line breaks after six-state recovery starts;
orientation or BODY acceleration is not invented for that model.
Custom TXT extrema over Payload Soft also search the pre-opening payload branch
when the selected time range includes it, then compare with the recovery result.

LLH heights and numeric altitude summaries remain WGS84 ellipsoid h. Input launch
and altitude triggers use orthometric H and the model datum conversion. Trajectory
KML absolute heights use the bundled EGM96 15-minute grid; landing outlines use
clamp-to-ground. Datum sources and hashes are recorded separately.

## Custom PNG

Each Y series has its own trajectory. Order of distinct units assigns the first
to the left axis and the second to the right. Three or more units cause an editor
warning and prevent saving. Labels are generated automatically and remain
editable; the right label is disabled when no right axis is used. Rows can be
reordered with the shared handle. X selection is in its own group. CSV/PNG menus
show localized names and units, as do TXT menus. Identifiers remain available in
the TXT source and search, without parenthesized suffixes in choice labels.

Each display-interval endpoint selects a time or a trajectory event. Filtering
uses flight time even when X is another quantity. Exact endpoints and known
left/right discontinuity probes are preserved at the same time for plots. Finite
one-sided values are joined, showing the physical jump without artificial missing
samples. Standard and custom plots share this sampling path; actual undefined
values retain gaps. Partly overlapping
bounds are intersected and reported; missing events, reversed or empty ranges
fail the plot. Changing interval visibility does not resize the Y area.

CSV trajectory changes disable unavailable toggles without rebuilding the whole
selection list. Format changes preserve the current TXT/CSV/PNG drafts. Disabled
custom definitions are skipped. Files are generated in memory and saved directly;
existing output files are protected from overwrite.

Plot typography uses pixel-sized fonts, independent of the GUI DPI: standard 2D
ticks are 20 px, legends are 18 px, axis labels are up to 24 px with DemiBold weight, and long
vertical labels fit their available span. 3D axis labels are 26 px DemiBold.
Collection plots use the same font factory. Image dimensions and the memory-only
PNG encoding/direct-write path are retained.

## Custom Monte Carlo comparison

Each named Monte Carlo job is an independent run with the existing files
(`result.txt`, `cases.csv`, `statistics.csv`,
`landing_ellipses.csv`, landing CSV/KML and PNGs), following the normal MC preset.
Physical input overrides inherit the current GUI values as they do today.

The override editor adds Calculation settings > Trial count (sim.montecarlo_runs),
Monte Carlo widths and unit choices, plus the enabled SIL programs,
in the normal GUI section order. Its candidates are built from
current navigation/schema metadata, not a fixed historic count of 13 widths. These are
absolute-value overrides without a set/offset toggle. Unselected fields inherit
the values fixed at Custom start. Seed settings remain inherited;
they are not override choices. Case state/profile restoration remains available.

The parent montecarlo_comparison.csv records one row per job/statistic: job ID/name,
requested/completed/successful/failed/uncompleted counts, actual seed, status,
applied overrides and effective uncertainty widths, quantity ID/key/unit, valid and
missing counts, mean, sample standard deviation, min/p05/p50/p95/max. Jobs without
statistics retain a status row. Conditions with unequal counts are never pooled.
MonteCarloLandingComparison.png uses a color per job, branch-specific point shapes,
common equal-scale East/North axes and sample 95% regions. The legend includes point
counts and failed/no-point jobs. These are observed-sample regions, not confidence regions.
Both outputs have independent switches; no MC jobs means neither file is created.
Custom 2D PNGs, Single comparison PNGs (including 3D), and the parent MC comparison
PNG have no in-image title. Axes, counts and ellipse explanations remain;
3D flight trajectories also omit legends. Other plot legends remain.
Existing computed cases/statistics are reused. Ellipses are calculated once when
the parent PNG is selected and shared with normal child outputs. PNG-only selection
does not format the comparison CSV. All files use the existing final Custom output
phase and direct memory-to-file writers without a disk round-trip or temporary file.
Collection output borrows supplied statistics instead of copying the full table.
Grid CSV/KML retrieves one landing point directly, sharing the same validity and
coordinate selection as landing plots without copying a complete case into an array.

## Custom TXT

Use `<<expression>>` in plain text. Series use a trajectory prefix, for example
`hard.altitude`, `soft.altitude`, `payload_hard.altitude` or `payload_soft.altitude`.
The insertion editor uses searchable choices from the canonical metadata.

```
Launch: <<launch_datetime>>
Dry mass: <<input.structure.dry_mass>>
Apogee time: <<time[apogee]>>
Payload altitude at 10 s: <<payload_hard.altitude[10]>>
Altitude at apogee: <<hard.altitude[apogee]>>
Maximum altitude: <<max[hard.altitude]>>
```

Connected numeric tags also form arithmetic, for example
`<<input.structure.dry_mass>>-50+<<hard.airspeed[hard.launch_clear]>>`.
Boolean inputs display `True` / `False` and retain a distinct type. Arithmetic,
unary signs, abs and numeric function arguments reject boolean and text operands,
including compact connected tags. No implicit conversion to 1/0 or string numbers.
Compact operator/operand pairs preserve precedence;
spaces/prose terminate this shorthand (`<<2>> / <<4>>` renders `2 / 4`).
Use one tag for a spaced or parenthesized expression, such as `<< (2 + 3) * 4 >>`.

The typed parser supports sample, max/min, abs, extremum times and inclusive
intervals, numeric literals, +, -, *, /, unary signs and parentheses. No code is
executed. Missing values are N/A. Division by zero and non-finite
calculations fail the file. Samples and extrema use the continuous native state;
unavailable attitude is never fabricated for a six-state branch.

The airspeed insertion editor has components but no coordinate selector; recovery
offers magnitude only. `duration` uses recorded calculation wall time (seconds),
`initial_true_azimuth` uses the resolved true azimuth (degrees). `run_datetime` and
`finished_datetime` use recorded calculation start/completion, formatted in local
time with seconds; they do not use the later file export time. Reports retain UTC.

### Scalar functions and decimal display

Functions use `name[argument,...]` inside one `<<expression>>` tag. Names are
case-insensitive; parentheses group arithmetic and no leading `=` is used.
Only registered operations execute; there is no scripting or external evaluation.
Function names, labels and arities are shared by the parser and insertion editor.

| Expression | Result / meaning |
|---|---|
| `pow[2,3]` | 8; real-valued powers |
| `sqrt[25]` | 5; nonnegative square root |
| `hypot[3,4]` / `hypot[2,3,6]` | 5 / 7; stable norm of two or three numbers |
| `min[3,-2,8]` / `max[3,-2,8]` | -2 / 8; at least two numeric arguments |
| `round[1.23456,3]` | 1.235; a number, not fixed-width text |
| `floor[-1.2]` / `ceil[-1.2]` / `trunc[-1.2]` | -2 / -1 / -1 |
| `fixed[1.2,3]` | `1.200`; final display only |
| `sin_deg[30]` / `cos_deg[60]` / `tan_deg[45]` | 0.5 / 0.5 / 1 |
| `asin_deg[0.5]` / `acos_deg[0.5]` / `atan_deg[1]` | 30 / 60 / 45 degrees |
| `atan2_deg[1,-1]` | 135 degrees; arguments are Y, X |

Every trigonometric function also has a `_rad` variant. Direct functions take
the named angular unit and inverse functions return it. Bare `sin`, `cos`, etc.
are not accepted. `atan2` rejects the zero vector. Tangent rejects exactly
represented odd right angles; near a pole its finite result can still be large.
Square roots of negative values, inverse sine/cosine outside [-1,1], invalid
real powers (including 0 to a nonpositive power) and non-finite results are errors.

`round[value,digits]` requires integer digits from -15 to 15 and rounds halfway
away from zero: `round[-2.5,0]` is -3; negative digits round tens/hundreds, etc.
`fixed[value,digits]` requires integer digits from 0 to 15, uses the same rounding,
preserves trailing zeroes and removes negative zero. It is allowed only as the
outer expression result; formatted text cannot enter arithmetic or other functions.
Calculations use binary double precision, not exact decimal arithmetic.
Arity/types and literal digit bounds are checked on save; runtime domains and
computed digit bounds are checked at output. Missing data propagate as `N/A`.

The existing `max[series]` / `min[series,start,end]` and `time[max[series]]`
retain their continuous-state extrema path. Numeric min/max return numbers with
no extremum time. New scalar functions require sampled values or extrema, not an
unsampled series. Boolean/text values remain prohibited as numeric operands.

```
Airspeed: <<fixed[hard.airspeed[hard.launch_clear],3]>> m/s
Example: <<sqrt[pow[3,2]+pow[4,2]]>>
```

### Expression editor

The editor uses the TXT body and its right-hand named-argument panel, described in
Inline TXT editing above. Choosing a function/value updates the body immediately;
searching does not change it. Localized labels omit identifier suffixes, while
canonical identifiers remain searchable and are retained in the source.

The shared typed parser validates expressions. The tolerant inspector only locates
names/arguments, including incomplete tags; it is not an alternative evaluator.
Syntax colors, delimiter matching, error underlines, hover hints and completion
operate in the body. Completion accepts Tab/Enter, Esc dismisses it, and ordinary
TXT Enter inserts a newline. Constant previews use the same evaluator; flight data
is not evaluated while editing. Empty/invalid input remains editable but cannot
be saved. Runtime-dependent errors retain output-time validation.

Body and argument edits share Ctrl+Z/Ctrl+Y. Existing fixed expressions use the
same named arguments as other functions. There is no child expression dialog,
separate display-format panel, Apply button or second expression draft. The
resizable custom-output dialog reuses existing controls and display scaling.

### Later TXT extensions (not implemented)

1. Consider time-weighted mean, RMS and integration over explicit intervals, then
   derived series expressions such as vector norms. Current arithmetic rejects
   unsampled series; this needs a series-expression representation and evaluator,
   not just new function names. Retain registered native extrema as the fast path
   for existing leaf quantities. Evaluate new operations on continuous state,
   split at phase/event boundaries and check convergence independently of CSV
   output spacing. Do not silently align different trajectory scopes.
2. Consider named reusable expressions in a separate calculation-definition
   section, with dependency/cycle checks. Conditional expressions, differentiation
   and arbitrary user code are not part of the initial extension.

Consider compiling definitions once and reusing sampled evaluations. Preserve N/A
handling for unavailable data and explicit errors for invalid arithmetic. Existing
numeric expressions have no dimensional algebra; adding mandatory unit checks
would be a separate contract change, not an implicit part of these extensions.

## Plot axes and legends

Plot axes use readable 1/2/2.5/5 × powers-of-ten ticks, with precision chosen from
the step and no negative zero. Left/right axes scale independently. White framed
legends show actual color and line style with black labels; area/point/cross keys
also identify shading and landing markers. Ordinary/custom legends avoid sampled
curves where possible; very large legends go below the plot. Distribution frequency
ticks are integral and landing maps retain equal physical East/North scales.
Shared legend text uses 90% of the caller's font size (normally 20 to 18 px), with
compact row spacing, 6 px vertical padding and a 32 px line sample. Measurement and
painting use the same reduced font so corner placement and below-plot layout remain
consistent. Axis fonts and plot data are unaffected.
This changes rendering only, not sampled values, units, CSV or physical summaries.

Visible bounds follow finite data pairs, with 5% padding for non-time axes and
small nonzero spans for constant data. Nice ticks lie inside these bounds rather
than expanding them to outer tick boundaries. Time axes start at the displayed
data interval, not necessarily at zero. Payload 3D bounds begin at separation
and do not force sea level; East/North projection is on the
plot base, not an implied terrain surface. Landing maps also include nominal
points and avoid adding two unnecessary tick divisions.

## Parallel output

The existing multiprocessing setting controls C++ threads. Trajectory evaluation
stays ordered; CSV number formatting uses batches of at most 512 rows and up to
four workers. PNG rendering stays ordered and shares the dense cache; compression
and direct destination writes overlap later work in at most two encoder workers. Images
and per-batch rows have bounded lifetimes. Pending writes are joined on success,
failure and cancellation; duplicate image names are rejected. Turning the setting
off makes these operations sequential. It does not remove the GUI background worker.

Monte Carlo local sensitivity (probes, MonteCarloContributions.png, MonteCarloSensitivity.png and
sensitivity.csv) was removed in specification 1.292; no extra nominal-reference flights are run.

## Grid / Monte Carlo

### Comparison mode (contract 3.92)

`comparison.mode` (Monte Carlo settings, startup/history scope) is Off, Nominal (default) or Input.
Off writes no comparison output at all: no reference lines or markers, no reference columns in
statistics.csv, no comparison columns in cases.csv, no comparison or nominal-flight section in
result.txt; the nominal flight is not computed. Off writes the dispersion outputs; Nominal and Input write the same
separate comparison outputs (spec 1.302, `collection_files`). Nominal compares every case with the nominal flight for the
items whose switches are on (all items when none is on; quantities the nominal flight lacks are dropped). Input compares every case with the
input values whose switches are on: body ballistic and parachute landing points, apogee altitude
(absolute, 0 m reference like `apogee_altitude_m`), apogee downrange, launcher-clear velocity,
maximum airspeed, and the times of launcher clear, apogee, first parachute deployment, ballistic and
parachute landing. Times are from ignition (X+) or, with `comparison.time_reference` = Liftoff, from
each case's liftoff (Monte Carlo case records carry `events.liftoff_time_s`). There are no tolerances.
Errors are simulated minus input; landing errors are distances on a local tangent plane at the input
point (earth radius 6371008.8 m). Each item term is the percentile rank of |error| (landing points:
distance) among the scored cases (0..1), so all items share one scale. Item weights are 1 / sum of the
squared correlations between item ranks, normalized, so items carrying the same information share one
weight; the weighted mean is the fit term. The RMS of the sampled-input deviations from nominal
(deviation / +/- width, the case `deviations`) is ranked the same way as the nominal term, and
score = (1 - w) x fit + w x nominal (lower is closer), w = `comparison.nominal_weight` (10% steps,
default 20%, 0 when no input is sampled). result.txt lists each item weight. Cases with every item valid are
ranked; the lowest 5% of scored cases (at least 10) form the closest set. Ranks keep an input outside
the simulated range from dominating the score. Grid output is unchanged.

- cases.csv appends, per item, `comparison__<item>_error`, the landing `_east_m` / `_north_m`,
  `comparison_liftoff_time_s` (liftoff reference only), `comparison_score`, `comparison_fit_term`,
  `comparison_nominal_term`, `comparison_rank` and `comparison_closest`. result.txt prints positive
  differences with a leading +. Item ids: ballistic_landing_point, parachute_landing_point, apogee_altitude,
  apogee_downrange, launch_clear_velocity, max_velocity, launch_clear_time, apogee_time,
  parachute_time, ballistic_landing_time, parachute_landing_time.
- Monte Carlo statistics.csv and convergence.csv have no nominal columns.
- Nominal and Input do not write statistics.csv, convergence.csv, landing_ellipses.csv, landing KML,
  MonteCarloDistributions.png or the four input-response dashboards.
- result.txt (Grid and Monte Carlo) starts with a Summary (cases, completion, seed, sampled widths,
  comparison mode) followed by numbered fixed-width tables: outcomes with the mode reference and its
  percentile, landing regions, sampled inputs, P95 stability
  and failures. It carries no explanatory notes.
- With a comparison result.txt instead lists the best case (inputs, difference from nominal, range, limit
  reached within 0.1% of the range), the comparison items (reference, best, difference, weight, simulated
  min/max over all cases), the best case of each run, the ten closest cases, sampled inputs and failures.
  The closest set remains only as the `comparison_closest` column of cases.csv.
- Search (spec 1.299): in Input mode with at least one item, one sampled input and 40 or more cases, the
  first max(20, 20%) cases are the plain uniform draw and CMA-ES with restarts proposes the rest, 10 per
  generation with two generations in flight, inside nominal +/- width. The score scale and item weights come from the uniform cases, so
  scores can exceed 1. Case records carry `search_run` (0: uniform) and `search_generation`; cases.csv adds
  `comparison_search_run` and `comparison_search_generation`. Rank 1 is the best within the case budget.
- Comparison images: `MonteCarloScoreScatter.png` (score against each sampled input),
  `MonteCarloSearchInputs.png` (inputs of the best case of up to eight runs inside nominal +/- width) and
  `MonteCarloSearchHistory.png` (best score so far against the number of cases, log score axis).
  `MonteCarloLandingPoints.png` draws the input or nominal points and the best case of each run without regions.
- The result is one set of inputs close to the input values within the sampled ranges, not a probability
  distribution or a unique reconstruction of the flight. Scatter trend curves are drawn only in Off mode.

### Input-response scatter plots

Monte Carlo Standard/Full select four input-response PNG dashboards:
`MonteCarloLaunchClearScatter.png`, `MonteCarloApogeeScatter.png`,
`MonteCarloHardDownrangeScatter.png`, and `MonteCarloSoftDownrangeScatter.png`.
Minimum omits them; Custom exposes independent switches. Recovery downrange
requires the main parachute. The switches use startup/history scope only.

Each dashboard splits active inputs with nonzero uncertainty into separate panels
(up to three columns), with a common response-axis range. The apogee plot uses
the existing absolute `apogee_altitude_m` value, referenced to 0 m. It does not
subtract launch or terrain height. Relative-to-launch and AGL quantities remain
explicit options. Existing ellipsoid/MSL definitions are preserved.
Thrust, burn time and other scale inputs use percent of nominal; position and
timing offsets retain their units. Launch azimuth is shown as a signed offset
from its nominal input to avoid a spurious 0/360-degree spread.

The orange least-squares trend is quadratic with six or more valid points and
at least three distinct input values. Other cases use a line when possible;
constant inputs have no fitted trend. Reorthogonalized QR on centered/scaled x
avoids normal-equation conditioning problems. Trends are evaluated only within
the observed valid input range, with fit degree and R-squared shown per panel.
Constant responses report R-squared as N/A. These are associations under joint
sampling, not isolated design changes or sensitivity shares.

Physical simulation success is checked separately from output success. Missing
responses are never replaced by zero; available x values are shown as red marks
below the axis and excluded from fits. All-zero uncertainty produces an
explanatory image. Existing case records are reused without additional flights,
nominal calculations or sensitivity probes. Existing CSV columns are unchanged.

### Collection processing

Case progress shows counts only during case calculation. Aggregate output and
sensitivity progress use their own phases and filenames. Case workers do not
publish each internal calculation step to the main display. Wind disabled means
calm air in every mode; Grid uses one case and Monte Carlo omits wind variation.
Admissible uniform bounds and applied
case inputs are recorded; real unsuccessful flights are retained without redraw.

Collection exports include case/summary tables, Student t mean intervals,
quantiles with binomial order-statistic bounds, empirical sample 95% landing regions,
branch KML, grid tables/plots and selected distributions. Inactive payload files
are skipped. Full output was checked for Single/Grid/Monte Carlo/Custom, including
payload, detailed parent recovery and disabled branches (specification 1.241).

The local sensitivity outputs (MonteCarloContributions.png, MonteCarloSensitivity.png and
sensitivity.csv) were removed in specification 1.292.

## Blender animation

PayloadHardFlightAnimation.blend (output contract 3.85) contains Vehicle and Payload,
with independent actions and paths, from launch to payload ballistic ground contact.
Before separation the payload follows its mounting point; afterward it uses its
own trajectory. Mesh-center offsets follow each component CG. The vehicle holds
its ground-contact transform after landing. Both ground and follow cameras target
the payload object, whose origin is the payload's dry CG point. Exact separation and vehicle landing keys supplement the FPS grid.
The payload specification model is a capped cylinder. Its optional file model is
independent of the vehicle and reads authored geometry without automatic
normalization. Manual scale/angles calibrate units and orientation; place the
origin at the geometric midpoint.
Both models use independent manual uniform scale and XYZ angles. The new switch is included in
Single Full and skips output without a separated payload trajectory.


Single Full or selected HardFlightAnimation.blend produces a ready-to-play
Blender 5.1 project. C++ edits a bundled, hash-checked data template and writes
mesh, dense FPS animation, flight path and follow camera directly. The initial
Cube has been removed. The template light, its data and list references are also
removed before expanding animation keys, together with the unused template
material and every custom property of the template (scene and objects; several
described the template rather than the run). Objects are the rocket (including
canopy and line for detailed recovery), flight path and overview/follow/ground
cameras (spec 1.289: no separate CG Target empty). The template overview camera stays:
it is the view camera of the template's 3D views and the file fails to load without it.
PayloadHard keys the FPS grid plus the separation and vehicle landing instants only.
Flight path curves trace the body-fixed dry CG point (spec 1.287), which is the
vehicle object's origin (spec 1.289). Blender Z is the absolute height (launch
altitude plus the launch-relative up position); the ground camera position, entered
relative to the launch point, is raised by the launch altitude as well (spec 1.288).
No runtime Python script or installed Blender is needed.
Hard and Soft have separate output switches. Soft is written only when selected,
the main parachute and its additional settings are enabled, and a Soft trajectory
exists. Its switch remains operable when either parachute setting is off.
Recovery/payload states without attitude do not receive invented rigid-body
animation. Position maps to X=east, Y=north, Z=up.
With the detailed recovery, the Soft ground camera zoom uses half of the reach from
the vehicle centre to the canopy (half body length + line length + canopy diameter)
as its radius, not only the vehicle, so the canopy stays in frame (spec 1.279).
Quaternion normalization and sign continuity are retained.

Manual model transforms (output contract 3.86) use out.animation_model_scale and
out.animation_model_angle_x/y/z for the vehicle, and out.animation_payload_model_*
for the payload. Defaults are uniform scale 1 and angles 0 degrees. Scale is
positive (0.000001 to 1000000); angles are -360 to 360 degrees. Model origins are
the tail centre with the nose toward +Z (spec 1.280): generated meshes are built
that way. In the .blend the mesh is moved by minus the dry CG (from the tail),
so the object origin is the body-fixed dry CG point (spec 1.289).
Imported meshes only are scaled about the authored origin, rotated about X, Y and
Z in that order, then moved by out.animation_model_offset_x/y/z (and the payload
equivalents; mm, default 0): the shift that brings the tail centre to the origin.
Faces whose material is named Polaris Rocket Body, Nose or Fins keep that colour (formats
other than .blend, spec 1.341); all others use the body colour.
There is no automatic centering, axis inference, fitting, or nose-direction detection.
The old automatic-fit switch and model initial-roll field are removed, without
legacy conversion branches. Manual values use startup/history scope and common
numeric commit validation. Camera bounds and follow distance use the transformed
mesh. These changes do not alter physical attitude, aerodynamic geometry or
recovery attachments/canopy/line geometry.

The Hard/Soft switches occupy two columns. The Follow Camera is the active camera
initially (spec 1.283). Each blend also contains a fixed Ground Camera with a
Track To constraint targeting the vehicle object (the payload in PayloadHard),
whose origin is the body-fixed dry CG point (structure.dry_cg); it stays at the same body
point while the CG shifts. The PayloadHard follow camera targets the same object, and
the Follow Camera location follows that point (spec 1.281, 1.282, 1.289). The Ground
Camera near clip is animated to half the clearance between camera and vehicle (distance
minus 1.2 body lengths, plus line and canopy for detailed recovery), and the Follow
Camera near clip is set the same way, so distant views keep depth precision and inner
parts of detailed models do not show through the outer skin (spec 1.289).
Existing Follow Camera remains available.
Ground camera position is specified relative to the launch origin, in metres,
by `out.animation_camera_x/y/z` (X east, Y north, Z up). Defaults are
`(15, -15, 1.6)`, each bounded to -1000000..1000000 m. Hard and Soft share
this fixed position, independent of their branch start positions. These fields
use the animation startup/history scopes. Camera position and parachute attachment
XYZ use the same horizontal numeric-row renderer as min/max/step inputs.
The framing factor is 0.42
(previously 0.55), giving a wider view even after automatic zoom adjusts.
Camera-data lens animation uses
the actual model radius and distance to the rocket, 0.8-second forward/backward
log-focal smoothing, and a single-peak monotonic envelope. It zooms in and then out
without repeated reversals. Focal length is bounded to 1–5000 mm; extreme distances
can therefore yield a smaller subject. The ground view frames the rocket; use the
Follow Camera for the full recovery assembly. The Camera ID owns its lens action
and slot, separate from the object's fixed location. Serialization follows the
[Blender camera](https://raw.githubusercontent.com/blender/blender/v5.0.1/source/blender/makesdna/DNA_camera_types.h)
and [tracking constraint](https://raw.githubusercontent.com/blender/blender/v5.0.1/source/blender/makesdna/DNA_constraint_types.h)
definitions and the bundled template's SDNA layout.
Before evaluating/allocating animation frames, a conservative 512 MiB output
estimate includes the ground lens, trajectory points, model data and additional IDs.
Oversized settings fail early with a request to reduce FPS or model size.

Custom PNG interval defaults are the global SIMULATION_START/SIMULATION_END
events. Each plotted branch is clipped to its own valid range; existing saved
intervals retain their values. Trajectory start/end events remain separately available.

Soft uses separate rocket, canopy and line meshes with object location, quaternion
and scale keyframes. Rocket location accounts for the CG offset; canopy orientation
is a visual construction along the line, not a simulated canopy attitude. Each mesh
is stored once, independent of the frame count. The project is self-contained:
new exports do not create or require an MDD cache. Old exports still need their
existing companion until regenerated. FPS is preserved; the former 512 MiB
vertex-cache limit is removed by changing the representation.

Detailed recovery also adds SoftAttitude, SoftAngularVelocity, SoftAcceleration_BODY,
SoftAirVelocity, RecoveryLoads, RecoveryLine (extension), RecoveryCanopyVelocity_NED
and RecoverySuspensionAngle PNGs. Standard includes SoftAttitude and RecoveryLoads;
Full includes all eight. They are emitted only for an enabled coupled recovery model
with a computed Soft trajectory. The same registry feeds custom TXT/CSV/PNG: line
loads/extension/rate/energy/dissipation, canopy position/velocity/acceleration/airspeed,
line forces/torques, corrected body CG and off-diagonal inertia. Undefined samples
are N/A, not fabricated zeros. Off-diagonal entries are Ixy/Ixz/Iyz, not principal
moments or unsigned products of inertia.

Specifications generates a rocket from structure geometry and a matching
Barrowman result when available. File imports static geometry and transforms
through native .blend readers and Assimp (OBJ/STL/FBX/glTF/GLB/older blend).
Automatic fit aligns the major axis, estimates the nose direction, centers the
model and uniformly scales by the geometric mean of length/diameter fits.
GLB is an input format; there is no GLB export or built-in 3D viewer.

External materials, textures, curves and modifiers are not fully recreated.
This limitation is recorded in result.txt. Not every format/model combination
has been verified; generated and OBJ-derived projects were checked. Renderer
appearance and TXT layouts differ from the old implementation.

## Evaluation and validation

Single does not precompute every full log before output. Plot requests evaluate
only required groups, and share scope/time/side samples within an approximately
64 MiB cache per output context. Cached rows are read by reference. Column and
quantity lookups are indexed rather than repeatedly scanning metadata.
CSV evaluates its selected columns together per row. KML resolves the geoid
resource once per file and reads all three coordinates from one cached row.
Same-source geoid grids are reused. These changes do not alter integration,
physical formulas, event times or the CSV tick rule.

Serializers check write/commit errors; selected tests check CSV/PNG/KML structure. This is
not physical-flight validation or proof of visual equivalence. Details and
remaining limits: C++ migration checks（過去の検証資料は整理済み）.
## Output audit (2026-10-15)

OutputColumn resolves the advertised CSV/PNG/TXT columns and native quantities in
one place, including effective canopy CdS. Alpha and beta convert native radians
to the declared degrees for samples and TXT extrema. Trajectory CSV rows use only
global ticks; their Events cells retain exact X+ timestamps, while result.txt uses
the readable millisecond event list.

Uncorrected thrust CSV evaluates the engine table directly. Pressure-corrected
thrust CSV ends at the earlier of the table end and the available flight history,
so an early forced stop does not query a nonexistent future state. Custom output
files participate in progress reporting; extension matching ignores case and
Windows device names are rejected. Failed outputs retain their directory and
filename context. See ../README.md for current limitations.

## Standard plot parity (2026-10-15)

`*_trajectory_3d.png` uses recorded East/North components, equal physical scale,
common 1/2/5 tick spacing, plot-base and side-wall projections, branch-relevant
events and the reference 15-degree elevation / 45-degree azimuth. Vehicle
altitude is ellipsoid height. Payload 3D retains the reference launch-height
minus local Down convention and begins at payload separation without a parent
prefix. Payload recovery includes its ballistic interval
between separation and deployment. Events use exact dense states rather than
linear interpolation between output ticks. Paths have at most 5000 points.

`ballistic_trajectory.png` and `parachute_trajectory.png` plot time against ellipsoid altitude with red powered,
blue ballistic and green recovery phases. Other standard plots retain the
reference quantities, legends and units. Attitude masks singular azimuth/roll
and wrap jumps, and shades singular intervals. Custom plot axes remain editable.

PNG uses fast lossless compression; file sizes may increase. Plot rendering is
Qt-native, so font metrics, label placement and raster pixels are not claimed
identical to Matplotlib. See ../README.md for current limitations.

## Maintenance consolidation (2026-10-15)

Output contract 3.15 uses explicit trajectory scopes and PNG series arrays.
The old auto scope and single-y conversion have been removed. Filenames and
units share one implementation with the editor. Normal flights summarize
existing states without constructing sparse log arrays; full CLI logs remain
available. Resource location and output state schema are shared per process.
See ../README.md for current limitations.

## Output consistency (2026-10-17)

Launcher-clear time, ground speed and inertial CG acceleration are shared by Single/Grid/Monte Carlo summaries and local sensitivity. result.txt shows the three quantities together under Flight Summary. The acceleration report uses G; the common numeric field uses m/s². The recorded clear state precedes a simultaneous payload separation, while an explicit TXT time sample selects the right limit after transitions.

Launcher acceleration now follows the actual constrained CG motion, including held contact, fixed-rail motion and tipoff, rather than the unconstrained Flight diagnostic. ECI acceleration is the inertial velocity derivative; NED/BODY acceleration is its projection. Free thrust/aerodynamic force, constraint reaction and suspension force remain distinct quantities.

Payload NED acceleration columns are registered in the common column, unit and grouping tables. CSV, custom PNG/TXT samples and continuous extrema use the same scalar/component/norm identifiers, including consistent angle conversion. Japanese labels omit the old magnitude suffix and put the component before the coordinate frame. Total values remain vector norms.

result.txt is the only standard text event report. Native result JSON retains event
source/details, and CSV Events cells retain exact timestamps for machine use.

Custom TXT insertion shares the PNG quantity order, labels and categories. Frame and
component are part of each quantity, not separate selectors. Choice labels show
localized names/units; TXT identifiers remain in source/search. Each custom PNG stores `show_legend` (default true);
Standard legend entries omit units, which remain in axis labels. Custom PNG default legends use Name [unit], without the trajectory suffix. Custom PNG axis_labels.x and axis_label_auto.x support an editable automatic X label, like the left/right labels. Each series may store a legend override; a missing or blank override uses the quantity caption with its unit. The editor restores automatic labels when cleared and preserves series labels through reorder and Undo/Redo.
Optional `axis_ranges={x|left|right:{min?,max?}}` fixes axis bounds in each axis' display unit; a missing bound stays automatic, a fixed bound is used without padding, and lines outside the range are clipped. Non-numeric bounds or min ≥ max are errors; a right range is ignored without a right axis. The output list menu can duplicate a definition as `name (n)` (first free n from 1) directly below it.

## Input snapshots (3.1.9)

Single exposes an unboxed input switch above Data/Logs. Grid/Monte Carlo expose
exactly input, result.txt, landing_point.csv under Individual Files. The common
result.txt switch controls the parent report; case result switches are independent.
Case landing_point.csv includes all available vehicle/payload landing branches.
Each preset includes the compact case outputs. No additional case graphs/logs are
needed because the parent already reports cases and statistics.

input contains state.json, source thrust.csv, resolved u/v wind.csv, Cd.csv,
CNa.csv and CP.csv. Constant coefficient snapshots are two-row CSVs;
state keeps Constant sources. File sources use relative references beside state.json.
Thrust is the resolved source profile, with an optional original weighting column;
it is not an applied-thrust history resampled on output times. No root-level copies
of these input files are emitted. GUI import reads input/state.json.

state.json restores physical case inputs as Single and deliberately leaves each
user's end condition, integration/output step and output choices unchanged.
Reproducing numeric results requires matching those settings, bundled model data,
height datum and any external terrain data separately. Input is not a promise of
bitwise reproduction with arbitrary runtime/environment settings.

Input curves are serialized once per shared identical-flight group;
case-specific state and identifiers stay separate. Custom retains all buffers until
its existing final output phase. Destination writes create no temporary files.

`*_trajectory_3d.png` files have no legend/title. Plot axes retain physical equal scale,
with a tight crop around axes/events instead of a canvas-centred title forcing blank
margins. This applies to normal and comparison 3D graphs.

Barrowman result.txt contains only bw inputs with schema units, accepted fin,
configuration, aerodynamic/drag results, constraint checks and evaluation conditions.
Search method/manufacturing increment and model limitations remain explicit.
Unrelated simulation/GUI state is omitted. Parachute result.txt separates its own
inputs and design results; raw internal JSON is not the main design report.

### 3.1.14 maintenance

Public plot and aggregate-output declarations are consolidated in writer.hpp;
plots.cpp and aggregate.cpp retain their rendering/statistics responsibilities.
CSV row/header buffers reserve the selected column count before formatting.
That declaration/buffer cleanup preserved column ordering, numeric precision and contract 3.44.
The subsequent standard-only comparison, global interval and ground-camera changes use contract 3.45.

### BODY +Z convention (contract 3.47)

All internal and exported BODY vectors use X reference-right, Y reference-down,
Z tail-to-nose, a right-handed frame. Roll inertia is Izz, pitch Ixx and yaw Iyy.
Angular rates, forces, moments, corrected CG and the recovery tensor follow the
same XYZ ordering. WIND retains its along-flow X axis; ECI/ECEF/NED and the
east/north/up camera position are unchanged. The acceleration definition is unchanged.

Generated meshes start along local +Z. Manual uniform scale and XYZ rotations
calibrate either model visually; physical initial attitude remains independent.
Settings and caches load their stored values without conversion, coordinate
checks, version checks or a migration reset. Users edit suspension XYZ, inertia
and custom BODY components as needed. Structural and numeric validation remains.
Settings and caches do not add a body-axis marker. Resolved input and results
describe the current +Z axes; their metadata does not gate input loading.
The original exported settings and existing results are not modified.

Coincident APOGEE/SOFT_APOGEE records at apex deployment are recorded once;
distinct recovery apogees remain available. Full numerical scope and comparison
tolerances are in Simulation/README.md version 1.169.



Monte Carlo output contract 3.71:
- Quantile point estimates retain linear interpolation. The pointwise 95% intervals
  use equal-tailed binomial order statistics, each tail at most 0.025; they are
  conservative for ties and are not simultaneous intervals across metrics.
  `quantile_ci95_method` identifies the method. Each endpoint has `_status`
  (`finite`/`unbounded`) and `_rank`; ranks 0 and n+1 indicate unbounded limits,
  serialized as null/empty CSV cells. No sample minimum/maximum is substituted
  for an unknown population limit. Sample standard deviation is null for n=1.
- Statistical values use `simulation_success`, falling back to `success` for
  older records. Output-only failures retain valid physical values. `success`
  continues to describe completion including case output. Case tables append
  `simulation_success` without changing the existing columns.
- `thresholds.csv` retains the conditional pass/Wilson columns and appends
  total/simulated/failed/missing/output-failed counts, confirmed passes divided
  by all cases, and a possible range after resolving unknown cases. The range
  is not a confidence interval. Output failures can overlap valid simulations.
- `convergence.csv` is selected in MC Standard/Full or individually in Custom.
  It uses prefixes in case-index order at 1,2,5 times powers of ten and the final
  case count. Metric statistics, pointwise intervals and simulation-success
  Wilson intervals are recorded. No additional flights, automatic stopping,
  sequential coverage guarantee or restart is implied. All-failed prefixes
  still have a status row. With the output disabled no convergence file is made.
- `local_sensitivity_share_percent` describes the fixed-reference nominal local
  response shares. `contribution_percent` remains an identical compatibility
  column. GUI captions use local sensitivity; existing PNG filenames remain.
  Sensitivity and case calculations share the runtime worker limit. SIL noise
  settings and streams are unchanged.

Distribution assumptions, admissible mass/CG conditioning and sampler sequence
remain unchanged. Monte Carlo permits up to 10000 cases; Grid remains capped at 1000.

Monte Carlo output contract 3.73 removes the restart feature added in 3.72.
No checkpoint folder, lock, compressed blob, restart metadata or dedicated resume
controls are generated. Case text remains in memory until ordinary selected output
is saved. The ordinary stop action remains; the next run starts from the beginning.
Existing result folders and old restart data are not deleted. The per-case SIL
layout and the statistical/status/convergence fields introduced in 3.71 remain.
Uniform sampling is retained; empirical correlations and alternate distributions
are not added without measurement data. See Simulation/README.md version 1.215.

The four Monte Carlo input/response scatter plots paint sampled points first and
the fitted trend last inside the plotting area, so dense point clouds do not cover
the trend. Line/point styles, QR coefficients, trend coordinates and R² are
unchanged (Simulation/README.md version 1.216; output contract remains 3.73).

Monte Carlo output contract 3.74:
- Removes the four performance-threshold fields, output selector, presets,
  `thresholds.csv` and threshold sections. Numerical simulation completion and
  failure/missing/output-failure counts remain. Legacy Custom snapshots discard
  only the retired settings; unrelated invalid overrides still fail validation.
- `landing_ellipses.csv` now has one sample-95% region per trajectory. It records
  target/observed coverage, inside/outside/valid/total/excluded counts, geometry,
  covariance rank, availability status, method, cutoff order/distance and axes.
  The former sigma/normal-coverage columns are removed. The empirical cutoff is
  the ceil(0.95*n)-th squared Mahalanobis distance, without interpolation. Ties
  can produce more than 95% inclusion. Failed/missing landings are excluded.
- Rank-two covariance produces an ellipse; rank one a line; rank zero a point.
  Fewer than 20 valid points are labeled `limited_sample`. Zero points produce
  no region. Geometry is local-plane, not a globally valid geodesic envelope.
  Outlines use a 360-segment circumscribed polygon so display chords do not trim
  the analytical ellipse. CSV axes/coverage describe the analytical ellipse.
- The landing PNG separates body/payload ballistic/parachute branches, uses
  equal East/North scales within each panel and marks launch, nominal landing,
  sample center and observed inclusion. All points remain; dense dots are lighter.
  Custom comparisons use the same regions, drawn after all point layers.
- Existing branch KML files use Polygon/LineString/Point as appropriate, with
  observed inclusion and denominator metadata in ExtendedData. The region is
  a sample description, not a future-flight probability or confidence region.
- cases.csv appends each branch's landing latitude/longitude columns, leaving
  existing columns in place. Missing/disabled landings are N/A. Sample
  landing regions can be reconstructed from one aggregate file without opening
  thousands of per-case landing_point.csv files.
- Distributions show per-bin percentages, observed central-90% P05-P95 shading,
  median and nominal. result.txt leads with execution counts, sample landing
  regions and concise outcome summaries, then requested/effective sampling
  bounds, descriptive P95 stability, local-sensitivity scope and nominal detail.
  No new output files are added; full numeric interval columns remain in CSV.
- Variation inputs retain independent uniform draws and existing normal-control
  sequences. GUI uses semantic groups and live requested/clipped ranges. New
  defaults are all zero; stored user values remain. First-parachute timing is
  inactive for SIL-controlled deployment, matching the existing solver behavior.
  SIL noise and physical solver equations are unchanged. See specification 1.217.

Monte Carlo output contract 3.75:
- Nine variation inputs select percent or physical units. Existing saved widths
  keep their previous unit when the companion choice is absent. Switching keeps
  the entered number; it does not convert it. Angles and deployment offsets stay
  in deg/s. Input-state contract 1.8 is retained.
- Physical profile widths add one constant offset at all nodes. Cd/CNa use
  coefficient offsets, thrust uses N, burn duration s, and wind speed m/s. CP
  percent scales the tail-reference curve; CP mm adds a positional offset.
  Scalar mass/CG/CdS samples remain actual physical values in both modes.
- Cases retain legacy sample keys. Profile alternate modes add `cd_offset`,
  `cna_offset`, `thrust_offset_n`, `burn_time_offset_s`,
  `wind_speed_offset_m_s`, or `lcp_percent_of_nominal` as applicable. The
  corresponding legacy multiplier/offset is retained at its nominal value.
  `cases.csv` builds sample/deviation columns by name; consumers must use headers.
- TXT requested/effective/observed ranges and scatter axes use the selected
  sample key and its unit. Physically clipped offsets can have a nonzero mean,
  especially when the source has zero nodes; limited cases remain reported.
  Requested-range previews and note paragraphs are removed from the GUI.
- Thrust offsets renormalize flow weights to preserve specified total propellant
  consumption. Source input snapshots reproduce the shifted motor, aero curves
  and wind, including pressure-corrected file motors. Custom comparison widths
  include unit choices. Local sensitivity keeps its original fixed-reference
  derivatives, independently of selected sampling units. See specification 1.220.

Monte Carlo output contract 3.76:
- Adds `second_parachute_cds_m2`, `second_parachute_timing_offset_s`, and
  `second_parachute_inflation_time_s` to samples/deviations/bounds, TXT summaries,
  scatter dashboards and fixed-reference local sensitivity. Cases now sample
  16 parameters; the original 13 draws retain their sequence. New widths default
  to zero. CSV consumers must use header names for the added sample columns.
- Second CdS selects percent or m²; inflation duration selects seconds or
  percent; timing offset stays in seconds. Companion choices and widths are
  available to Custom jobs. The GUI page/entry is named Monte Carlo settings.
- All three are inactive when recovery or the second stage is disabled. Only
  the timing offset is inactive under second-stage SIL control. CdS and inflation
  duration still describe the physical canopy after a command.
- Normal timer/altitude triggers receive the timing offset and are clamped at
  first deployment. An altitude condition that never occurs before ground does
  not create an opening. Late deployment does not take effect after landing/end.
  Full opening follows effective deployment plus sampled inflation duration.
- Input snapshots preserve the effective second-stage CdS, duration and timing
  offset for Single replay. Solver field
  `second_parachute_deployment_timing_offset_s` is optional and defaults to zero.
  Nonzero normal offsets add nominal time, offset and first-stage-clamp diagnostics.
  Input-state contract 1.8 and the sampler algorithm identifier are unchanged.
  See specification 1.221.

Monte Carlo output contract 3.77:
- Adds `first_parachute_inflation_time_s` to the existing parameter-driven
  samples/deviations/bounds, CSV/TXT, scatter and local-sensitivity outputs.
  The new width selects s/% and defaults to zero seconds. There are 17 draws,
  with the existing 16 retaining their sequence, and 12 unit selectors.
- First-stage inflation duration is sampled only when recovery is enabled,
  including physical inflation following a SIL command. Snapshots preserve the
  sampled `para.first_inflation_time` for Single replay.
- Widths/units/seed remain editable when the associated function is inactive.
  Inactive widths remain stored, but are not parsed for sampling, identical-flight
  detection or requested/effective-bound reporting. TXT/scatter use active inputs
  only. Timing offsets remain unused for stages controlled by SIL; inflation
  durations and CdS remain applicable. Fixed seed is used only when enabled.
- GUI commit-time validation and Custom override validation remain. No additional
  output file types or input-state contract changes. See specification 1.222.

## Output consistency review (contract 3.87)

The JP/EN output selectors use actual English filenames for
`landing_ellipses.csv`, `MonteCarloLandingPoints.png`,
`MonteCarloSensitivity.png` and `MonteCarloContributions.png`. Their explanations
remain in ToolTips. Saved filenames and user-defined names are unchanged.
The internal collection marker `case_result.txt` still appears as `result.txt`
because each case writes that actual filename.

Collection statistics no longer exclude the four registered payload landing
metrics (hard/soft landing time and downrange). They are included, when present,
in statistics, convergence, distributions, TXT summaries and Custom statistics.
Missing/inactive branches remain omitted from statistical rows, with missing
case counts retained for partially available branches. `cases.csv` appends
`payload_ballistic_landing_time_s`, `payload_ballistic_landing_downrange_m`,
`payload_parachute_landing_time_s`, `payload_parachute_landing_downrange_m` after all existing
columns. The previous header prefix and parent values are retained. Grid's
existing payload columns are unchanged. No additional flight calculations occur.

The Custom output editor now checks duplicate names with the same NFKC and
case-folding rule used by the writer, so full-width/half-width collisions are
reported when registering the output instead of failing at execution.

Full outputs were generated under controlled Single/Grid/Monte Carlo/Custom
fixtures, with payload/recovery on and off and detailed parent recovery. The
review checked 139 CSVs, 107 PNGs, 21 KMLs and 6 blend files: CSV structure and
selected source quantities, image decoding, KML XML/coordinate validity, blend
headers, selection suppression and input replay. Existing fixed-seed samples and
flight summaries matched the pre-change result. These are representative local
fixtures; the blend check does not establish Blender playback, and SIL program
artifacts were not re-exercised in this output-only change. Details are recorded
outside the project in output-audit-20261104. See specification 1.241.

## Technical specification alignment (2026-11-04)

The narrative specification is version 1.76 and the maintenance specification is
1.242. Their appendices are regenerated from settings schema 2.3 (435 main fields,
including 17 project-backed virtual fields, plus 40 separately stored SIL project
definitions) and output contract 3.87. This documentation update changes no physics,
solver tolerances, random sequences, CSV bytes or file selection behavior.

The parent uses six-state gravity/canopy translation for ordinary recovery only
when its component payload model is absent. With that model enabled, ordinary
parent recovery and payload recovery retain 13 rigid states, body aerodynamics,
residual thrust and attitude, adding canopy drag at CG without canopy torque.
The optional parent canopy/line model has 19 states. Expanded output metadata does
not create physical quantities absent from the actual trajectory.

Statistics use Student t intervals for the mean, equal-tailed binomial order
statistics for quantile intervals, and Wilson intervals for simulation completion.
Landing regions contain at least 95 percent of finite observed landing samples;
they are empirical ellipses, lines or points, not future-flight probability bounds.
The 18 summary variables include the four payload landing time/downrange values.
SIL execution is independent of output selection; a selected artifact is written
only when both the corresponding feature and its output are enabled.

# Qt runtime notice

Polaris uses Qt 6.8.3 Core, Gui, Widgets, Network and Concurrent and deploys
the required Qt shared libraries and plugins beside the application. Qt is
copyright The Qt Company Ltd. and other contributors.

The Qt libraries are available under commercial terms or the open-source
licenses declared by the Qt distribution, including LGPL-3.0-only for the
runtime modules used here. Polaris does not statically link Qt. The Qt DLLs
remain replaceable in the installed application directory.

Qt_LICENSES.txt contains the LGPL v3, GPL v3 and Qt GPL exception texts from
the QtBase v6.8.3 release. The LGPL applies to the dynamically linked Qt runtime;
including other license texts does not select a different license for Polaris.
The corresponding upstream source is available from:
https://download.qt.io/archive/qt/6.8/6.8.3/submodules/qtbase-everywhere-src-6.8.3.tar.xz

The distribution includes the QtBase SPDX software bill of materials generated
by the exact Qt SDK used for the build. It records module, source-file,
copyright and license identifiers for that runtime.

Qt licensing: https://www.qt.io/licensing/

Qt source: https://code.qt.io/cgit/qt/qtbase.git/

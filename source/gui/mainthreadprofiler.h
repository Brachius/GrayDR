#ifndef MAINTHREADPROFILER_H
#define MAINTHREADPROFILER_H

// Runtime toggle for the main-thread diagnostic profiler (implemented in
// guiapplication.cpp). The state persists in
// "D:/GrayDR logs/debug/gui-perf/profiler.ini", next to the logs it
// controls, so it survives package swaps. While disabled the profiler
// costs a single boolean test per event and writes nothing.
bool mainThreadProfilerEnabled();
void setMainThreadProfilerEnabled(bool enabled);

#endif // MAINTHREADPROFILER_H

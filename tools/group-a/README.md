# Group A — adaptive stationary responsiveness suite

One benchmark workflow, one benchmark-only instrumented debug APK, three independent emulators. The 122-item master register is unchanged. Group A owns exactly 14 rows. No GO button is clicked, no journey is initiated, and all GPS commands specify the same stationary coordinate.

- lifecycle: cold first display, interactive readiness, warm, hot, resume, Search-screen/query restoration through Activity recreation;
- UI: button, Search and Settings opening, route overview preview (no GO), actual theme setting and renderer path;
- search: first visible local result, complete local list publication, result-selection to calculated and rendered route preview.

Each case begins with two observations. Failures, missing proof, or a result at least 80% of its threshold trigger bounded additional observations (up to four; confirmed failures may stop after three). A target cannot pass from a single passing observation; a measured failure persists even if follow-up passes. Evidence is preserved for every observation and for every adaptive decision, including missing measurements. Extra diagnostics run after timed work. The consolidated report includes all 14 IDs even on worker/build failure.

Learning records in each worker artifact identify case, measured symptom, decision, and evidence. They are inputs for reviewing future harness improvements, not authority to change target thresholds, discard failures, or promote unproven causes. The preceding navigation workflow's emulator console disconnection demonstrated that independent jobs and serial ADB timing/diagnostic work prevent one failing scenario from destroying unrelated evidence. The cause of that disconnection was not established; no old measurements enter Group A.

All production source instrumentation exists only in the temporary workflow checkout. Build identity includes exact commit, data pins, and APK/harness hashes. Android emulator measurements are not physical-device performance. Window metrics measure app-frame completion rather than a physical display-present fence; native map callbacks measure GL submission, not GPU presentation. Search uses the actual offline result publication including debounce; a configured live search provider would require separate measurement. Hot return uses Android HOT TotalTime where reported or a same-Activity foreground-focus proxy. State restoration is defined here as retaining the previous search screen and text following Activity recreation.

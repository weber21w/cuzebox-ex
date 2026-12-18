# g1 audit: browser, Emscripten and Uzenet firmware copies (idx 8 28 29 33 34 35 36 37 38 39 40 43 46 52)

## Method
- Hashed every non-IDENT file in each copy after converting CRLF to LF, then matched each hash against every historical blob of that path in ~/dev/cuzebox-ex (`git log --all`). For firmware files, both locations were searched: browser_firmware/ and third_party/uzenet/. Script and output: g1/hist.py and g1/hist.txt.
- A variant counts as "in history on main" when its blob matches a commit on origin/main. Those variants are old versions, and main has moved past them.
- For each variant that is not in history, I took the added lines against the closest commit and checked whether each line appears verbatim in the om/ snapshot (g1/nonverb.py). I read every remaining line by hand.
- The firmware trees were also compared with the upstream sources: ~/dev/uzenet-master/custom-firmware (not under git) and ~/dev/uzenet-main/custom-firmware (git, with uncommitted changes).

Finding: the classifier's MISSING and CONFLICT labels for copies on base bffda5d are mostly false positives. Copies 34/36/37/39/40/43/46/52 are October deploy trees, older than bffda5d (bffda5d is the commit that preserved them). Their core files are older blobs, and main already holds those blobs.

---

## (A) Missing from main: should be merged

### A1. Uzenet firmware refresh to 2026-12-14 (Jump'n Bump arena compatibility 76, occupant KPH, RJ01 rejoin, new modules), in both firmware trees
- **Newest copy:** idx 28, /home/datastream/dev/uzebox-master/demos/UfoRace/build/latejoin/web/active-source/cuzebox-ex (JNB76-BUILD.json says: "Matching JumpnBump server arena compatibility 76 and occupant KPH; both firmware trees refreshed")
- **What it contains:** third_party/uzenet/** and browser_firmware/** in copy 28 are byte-identical to each other in src/ and include/. Each equals ~/dev/uzenet-master/custom-firmware (Dec 14) after LF conversion, except for A2 and one include placement (below). Relative to the backup commit 24f168d (RJ01) it adds:
  - The `un_snapshot_arena` / `UN_JNB_ARENA_STATE` arena mode: uc_receive arena-state packets, epoch fencing of reliable lanes on roster change, arena input packets, no lease expiry in arena mode.
  - The `arena_text()` score/KPH formatter and the arena ownership and index rules in un_endpoint.c.
  - un_oob.c arena guards, un_direct.c and un_snapshot.h changes.
  - New headers: un_jnb_arena.h, un_close_record.h, un_failure_record.h, un_network_bench.h, un_network_policy.h, un_radio_pace.h, un_runtime_trace.h, un_rx_filter.h, un_rx_path.h, un_startup_trace.h, un_stream_record.h, un_uart_handoff.h, un_uart_path.h.
  - New sources: un_rx_filter.c, un_rx_filter_at.c, un_rx_path.c, un_uart_path.c, un_feature_policy.c.
  - All of the RJ01 changes from 24f168d. Copy 28 is a strict superset of the backup branch: un_client.h and un_relay.h are identical to it, and the other files only add lines.
- **browser_firmware/ side:** copy 28 also replaces main's older bffda5d "audio47" browser_firmware with the full current tree. That tree adds un_boot_pace, un_boot_stream, un_browser.h, un_scores and un_diagnostics.h, and uses the newer un_wire and un_pace, which main has only in third_party. On main today, browser_firmware/ is behind third_party/uzenet/.
- **Never committed anywhere:** RJ01 combined with the arena changes exists only in copy 28, in ~/dev/uzenet-master/custom-firmware (no git history), and partly in 24f168d. uzenet-main HEAD (7564a10) has the arena changes but not RJ01.
- **Not on main:** `git log --all -S un_jnb_arena` and `-S un_snapshot_arena` find nothing. Main's third_party last changed in 5583dd8 (Nov 25).
- **How to port:** copy these whole files from copy 28, not the diffs/ files. The diffs/28_* files were made against the wrong browser_firmware base and are incomplete.
  - `third_party/uzenet/{src,include}/*` and `third_party/uzenet/snapshot.json`
  - `browser_firmware/{src,include}/*`
- **Caveats:**
  - **Snapshot hashes:** snapshot.json in copy 28 holds the Dec 14 hashes. src/un_endpoint.c and include/un_endpoint.h no longer match them because A2 was added later, so tools/test_uzenet.py will fail until those two hashes are regenerated.
  - **README:** third_party/uzenet/README.md still says the 2026-11-22 refresh.
  - **Untested build paths:** copy 28 was built only for Emscripten (`_obj_/emscripten`, only browser_un_* objects). The native ESP build, which picks up every third_party/uzenet/src/*.c by wildcard, was never built. I ran `gcc -fsyntax-only` on all 19 sources and they parse cleanly on the host. un_feature_policy.c and un_rx_filter_at.c compile to nothing outside ESP_PLATFORM.
  - **Makefile:** the browser Makefile list (`BROWSER_FIRMWARE = wire endpoint services game client direct relay pace oob`) did not change.
  - **Include placement:** copy 28 has `#include "../include/un_jnb_arena.h"` in un_relay.c. Upstream custom-firmware, which is newer (21:13), moved it into un_relay.h. Prefer the upstream form.
  - **Newer upstream files:** upstream also has un_beacon_trace.h and un_link_liveness.h, which copy 28 lacks. A fresh re-sync from ~/dev/uzenet-master/custom-firmware plus A2 is the cleanest route.

### A2. Four-seat drop-in "join gate": an opt-in application gate for late-join admission (UfoRace latejoin)
- **Newest copy:** idx 28 (Dec 16 14:31/14:37). The same gate on a pre-RJ01 base is in idx 29: /home/datastream/dev/uzebox-master/demos/UfoRace/build/latejoin/web/source/cuzebox-ex
- **Files:** `un_endpoint.h` adds `uint8_t join_gate; /* 0 automatic, 1 closed, 2 application-open */`. `un_endpoint.c` adds:
  - A request handler for `n==3 && p[0]==253 && p[1]==255 && p[2]<=1`, which applies to DROPIN profiles with config[17]==4 on the host seat.
  - `e->join_gate!=1` in the join-want condition.
  - Only in copy 28: `if(c->protocol==UR_PROFILE_DROPIN && !(c->lobby.active&c->history.local))return;` in ue_tick.
- **Where else it exists:** not in uzenet-master/custom-firmware. It is uncommitted in ~/dev/uzenet-main/custom-firmware (working-tree un_endpoint.c/h, plus DROPIN.md, server/un_room.inc and tests/test_dropin.c), on the pre-RJ01 base. In cuzebox-ex it is not in any commit (`git log --all -S join_gate` is empty).
- **How to port:**
  - RJ01 base: take copy 28's `third_party/uzenet/src/un_endpoint.c` and `include/un_endpoint.h`. The same content is in browser_firmware/.
  - Main's current (pre-RJ01) base: the diffs are /tmp/claude-1000/s/283709707926/scratchpad/diffs/29_third_party_uzenet_src_un_endpoint.c.diff, 29_third_party_uzenet_include_un_endpoint.h.diff, 29_browser_firmware_src_un_endpoint.c.diff and 29_browser_firmware_include_un_endpoint.h.diff.
  - The upstream firmware commit (uzenet-main) should land in step with this.

### A3. UNOS browser UART additions (browser_uart.inc)
- **Copies:** idx 36 (.../uzenet-master/build/browser-audio47-deployment-20261207/unos-deployed-source/cuzebox-ex) and idx 43 (.../uzenet-master/build/unos-web-source) are identical, dated Oct 26. Newest holder: idx 52, /home/datastream/dev/uzenet-master/UzenetBrowser/web-preview/emulator-src/cuzebox-ex (Dec 14).
- **What is missing from main:**
  - `AT+UART_CUR=223722,8,1,0,0` and `AT+UART_CUR=298295,8,1,0,0` are accepted in web_at_byte.
  - `AT+CIPSTAMAC?` replies with `+CIPSTAMAC:"02:55:4e:4f:53:01"`.
  - New export `web_read_spiram(address)` (uses cu_spir_get_state), next to web_read_sram.
- **How to port:** hand-merge only these hunks into main's browser_uart.inc. Do not take the copy's `+++` escape guard (`>=28636360U`, 1 s). Main's guard (`>572727U`, 20 ms, with comment) is newer. Do not drop main's `AT+F=3FFE` / `447443` radio lines either. Reference: `diff --strip-trailing-cr <(git show origin/main:browser_uart.inc) <copy36>/browser_uart.inc`.
- **Not taken:** the copy's browser_endpoint.c (3ecd886) is only older: it lacks main's `web_net_jnb_diagnostics`.

### A4. UzenetBrowser combined pad, mouse and keyboard input (browser_uart.inc + cu_vdev.c)
- **Newest and only copy:** idx 52, /home/datastream/dev/uzenet-master/UzenetBrowser/web-preview/emulator-src/cuzebox-ex (Dec 14 20:34–20:37)
- **browser_uart.inc:** new exports `web_browser_inputs()`, `web_browser_pad(buttons)` and `web_browser_key_scan(scan)`.
  - web_browser_inputs runs only when the guest writes 0xB3 to `iors[0x3e]`. It then creates a SUPERMOUSE32 vdev with low16 = 0xc000, binds the host mouse to P1 with the pad buttons in the low word, and keeps the UzeBus keyboard on P2.
  - These exports are called by UzenetBrowser/web-preview/frontend/app.js and the guest-access payload frontends.
- **cu_vdev.c:** in SUPERMOUSE32 packet build, when `(low16&0xc000)==0xc000` the high16 word is passed through without inversion ("mouse encoding is already low-active and wire-bit ordered").
  - Review before merging: this changes generic SUPERMOUSE32 behaviour for any vdev whose low16 has both top bits set.
- **How to port:** /home/datastream/dev/uzenet-master/UzenetBrowser/web-preview/emulator-src/cuzebox-ex/browser_uart.inc (the tail block after web_read_spiram) and the cu_vdev.c hunk at about line 431. Get the hunk with `diff --strip-trailing-cr <copy36>/cu_vdev.c <copy52>/cu_vdev.c`.
- **Not needed:** the cu_kbd.c additions in copy 52 (ESC 0x76, F6 0x0b, ext RCTRL 0x14) are already on main (B).

## (D) Unsure
- None beyond the review flag on the A4 cu_vdev.c hunk.

---

## (B) Already on main, in the same or a newer form
- **idx 8 (~/dev/cuzebox-ex-web-merge-20261208):**
  - browser_firmware/* and tools/test_web_*.js are identical to main.
  - third_party/uzenet/* is identical to 24f168d, which is already preserved as backup/uzenet-rj01-resync-20261218.
  - Makefile, Make_defines.mk and main.c are older blobs that exist on main (b4fb807/2570169).
  - Nothing new.
- **idx 38 (.../build/cuex-publish-20261022):** every differing file is the 28a8ec5 blob (browser_uart.inc, web_assets.h, main.c, Makefile, third_party, snapshot.json). Main contains this commit.
- **idx 33/35 (audio47 candidate-main / release-source):** Makefile and main.c are the bffda5d blobs. cu_avr.c, cu_avr.h, avconv.c, frame.c and frame.h are unrecorded variants, but every added line already appears verbatim in main's version. browser_firmware matches bffda5d.
- **idx 34/46 and the core files of 36/37/39/40/43/52:**
  - audio.c/h are a50ce80 blobs, avconv.c is 96992fe, frame.c/h are 4e44588 and cu_avr.h is 28a8ec5. These are all older blobs on main.
  - main.c 37e436c is older than bffda5d: it uses the old `rows = frame_run` path and lacks `audio_source_multiplier_set`.
  - cu_avr.c 161d815 is older than 28a8ec5: it lacks cu_uzenet_tick, the ESP_RESET pull-up handling and PINA uzenet routing.
  - Makefile 59d30c6 only lacks the audio_rate_regression target. Make_defines.mk is the 626e2d3 blob.
- **browser_uart.inc variants in idx 34/46, 37 and 39/40:** older than main. They have the 1 s `+++` guard, no radio AT+F lines, and (in idx 37) a fixed 13-byte entry batch. The only non-verbatim lines are those regressions.
- **browser_endpoint.c in idx 37/39/40:** the bd55361 blob (99c14f0).
- **Firmware variants in idx 37/39/40 (Oct 22–26 browser deploys: browser-emulator-source, doom-names, puzzle):**
  - They sit between 28a8ec5 and bd55361. Of roughly 300 added lines in un_endpoint.c, only about 36 are not verbatim in main, and those are earlier forms of logic main has since rewritten: snapshot_store/dirty, input_stream, UE_LIVE, the old DROPIN `history.local==2` paths, `UR_DROPIN` with a two-seat comment.
  - All identifiers exist in main's third_party/uzenet.
  - un_oob.h, un_session.* and un_services.c are the 28a8ec5/bd55361 blobs.
- **Firmware in idx 36/43/52 (UNOS):** browser_firmware is bffda5d plus un_wire.* and un_diagnostics.h from the third_party@9ba9f07 blobs, which main has in third_party/. The browser_firmware side is covered by A1.
- **cu_kbd.c in idx 52:** the key additions are already on main.
- **documentation/emscripten.md:** variant 47a750e differs by one "Excluded:" bullet wording, which main rewrote. Variant 6f430df is the 4ba38c2 blob, which is older.
- **tools/test_web_controls.js and tools/test_web_pointer.js, tests/microui_memory_layout.c (all copies):** identical to main after LF conversion. The classifier flagged them because of CRLF.

## (C) Not suitable for main
- **JNB76-BUILD.json (idx 28):** a per-deploy build manifest of source hashes. The useful facts from it are recorded under A1.
- **browser_firmware/DISPLAY_STATUS.md (idx 39/40):** upstream firmware documentation, identical to ~/dev/uzenet-master/custom-firmware/DISPLAY_STATUS.md. The feature it describes (UE_NAME_FORMAT/NAME_MAP/DISPLAY_NAME/COMPACT_STATUS) is already implemented on main.
- **config.cfg (idx 8, 28, 33, 38):** user settings, ignored.
- **_obj_/, publish tarballs, .git in idx 43:** build outputs and metadata.

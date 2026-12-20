# Video Slicer 1.2.0 checks

## Speed

The multi-file test used twelve distinct local four-second 320 × 180 MP4 files, alternating red and blue footage with AAC audio. One second from each file was saved in a single twelve-second MP4. After a warm-up, the three measured runs took 278, 328 and 338 ms with batch inspection, for a **328 ms median**. The earlier implementation opened each input in a separate helper and measured 542, 658 and 863 ms on the same files. This is a compatible stream-copy workload.

The table below records the 1.2.0 release run on the Windows x64 development machine with an Intel Core i7-1355U. The fixture is exactly 60 seconds of 1280 × 720 H.264 video at 30 fps, with AAC audio and a one-second GOP. It occupies 28,473,716 bytes. The three-file test uses twenty-second sections of this recording as separate inputs. All operations use keyframe boundaries and write to local storage. Joined exports use Auto. Individual files use Fast.

| Operation | Five warm runs in milliseconds | Median |
| --- | --- | --- |
| Save the range from 4 to 54 seconds | 221, 238, 350, 378, 317 | **317 ms** |
| Join five 10-second ranges from one recording | 457, 248, 318, 465, 497 | **457 ms** |
| Export 50 seconds from three files to one MP4 | 436, 336, 300, 287, 351 | **336 ms** |
| Save twelve 5-second files | 804, 709, 744, 468, 600 | **709 ms** |

The timed section includes command-line application startup, media inspection, cutting, output verification and saving. It excludes generating the input and deleting the results. The script checks that the expected number of files was created and checks the duration of every file in the final run. These numbers describe this fixture and machine. Storage, keyframe spacing, resolution, encoding and background load can all affect performance.

Run `python tests/benchmark.py` after a build to measure your machine. The hidden-window harness measured about 19 MiB working set for an empty window. This figure includes test code and excludes the separate engine used during active media processing.

## Checks

- **Multiple files.** `tests/multi.py` uses short videos with solid colors and distinct tones. It verifies packet identities for interleaved sources, the same cut times on different files and 66 individual files crossing the batch boundary. It checks the first selected canvas, rotation, letterboxing, portrait and square media, 24/25/30 fps inputs, 44.1 and 48 kHz audio, two tracks, missing audio, all-silent output, staged rendering and missing files.
- **Selection.** `tests/ui.cpp` imports two videos, splits each, unchecks sections, builds the export plan and decodes its metadata. It tests dragging in a mixture of valid and invalid files, undoing and redoing the import, moving a source to the front, skipping unchecked clips in the preview, reusing a source and cancelling an import. An empty selection disables preview and export.
- **Large frames.** A separate release check interleaved 3840 × 2160, 1080 × 1920 and silent 1280 × 720 clips over two rendering groups. The resulting MP4 decoded successfully at 3840 × 2160 with the four expected scenes in order. The demo combines 24 and 30 fps clips. It contains 234 frames in nine seconds, or 144 in six seconds with the middle clip unchecked.
- **Joining.** Remove a middle scene and verify all 240 retained video packets against the source. Put the last scene first and check the reordered packet list. Split at arbitrary points without removing anything and verify all 360 original frames are retained once.
- **Timing.** Generate colored scenes with distinct audio tones. Check a blue-to-red transition and its matching audio change, eleven clips across multiple render groups, fifty short ranges with nonintegral frame lengths, and thirty keyframe-aligned intervals over a full minute. Verify the decoded audio stays within one AAC packet of the intended minute. Reject a one-millisecond section in 30 fps material.
- **Joined formats.** Check silent MP4, multiple audio tracks in MKV, rotated MOV and soundtracks that end early. Verify ordered silence, 500 adjacent cuts, rejection of a 501st clip and temporary-file cleanup. Run `python tests/join.py` after the generated sample is available from `tests/media.py`.
- **Source protection.** Hash the original before and after the run. Request an existing output, the source itself, an invalid range and a broken input. Verify the app refuses them. Cancel an active encode and check for leftover temporary files.
- **Fast mode.** Compare compressed packet digests for a 720p H.264/AAC sample with an off-keyframe selection. For MP4, MOV and MKV, concatenate the packet digest lists of six timed clips and compare them with all 360 original video packets in order. For MPEG-TS, verify frame count and decode all six MKV outputs. The transport-stream bitstream layout changes during remuxing.
- **Precise mode.** Decode the result of an off-keyframe trim, check duration and frame count, and verify a timed split retains the last short part.
- **Format handling.** Check 29.97 fps material, rotation metadata on portrait MOV, silent sources, two audio streams, MPEG-4/PCM AVI, Unicode paths and filenames with spaces.
- **Interface.** Exercise the actual Win32 window procedure in a test window. Check splitting during playback, cutting out of order, reordering, removing clips, previewing across a gap and backwards, switching output modes, cancelling a joined export, handles, time edits, interval splitting, undo, redo, zoom, reset and invalid input. Capture views at 96 and 144 DPI. Audio checks use decoded PCM and a silent AAC test track.
- **Portable build.** Run `python tests/portable.py` after packaging. It checks both ZIPs and their digests, unpacks to a new Unicode directory, launches the GUI empty, with one or more files and with preselected ranges, then decodes a batch, a single-source edit and a mixed-source edit.

Run `./build.ps1 -Test -Package` in PowerShell 7 to rebuild the GUI and run media and interface checks before packaging. Use the separate portable and benchmark commands above for archive and speed checks.

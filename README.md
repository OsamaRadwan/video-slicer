# Video Slicer for Windows

A small, portable Windows x64 app for trimming clips from several videos, rearranging them and exporting one MP4 or separate files. It runs offline. The native C++ interface uses Win32 and GDI+. A compact FFmpeg process runs while reading, previewing or exporting media. Closing the program ends its workers.

**[Download Video Slicer 1.2.0 for Windows x64](https://github.com/OsamaRadwan/video-slicer/releases/download/v1.2.0/VideoSlicer-1.2.0-win-x64.zip)** · [Complete source](https://github.com/OsamaRadwan/video-slicer/releases/download/v1.2.0/VideoSlicer-1.2.0-source.zip) · [SHA-256 checksums](https://github.com/OsamaRadwan/video-slicer/releases/download/v1.2.0/SHA256SUMS.txt)

![Three videos with three checked clips ready to export as a nine-second MP4](docs/editor.png)

## Quick start

Extract **VideoSlicer-1.2.0-win-x64.zip** to a folder and run **VideoSlicer.exe**. Keep **ffmpeg.exe** alongside it. No installer, administrator rights, system codec packs or .NET runtime are required. This local build is unsigned.

1. Drop videos into the window or press **Ctrl+O** and select files together. **Add videos** or **Ctrl+Shift+O** appends more without losing edits. Dropping new files on an open project also appends them.
2. Click a clip in the right panel to switch videos. Each clip has its own start and end. Drag the handles, press **I** or **O** at the playhead, or click a time to type a value. Press **S** for each split, even during source playback.
3. Check the clips you want. **X** toggles the active clip and **Ctrl+A** toggles all. The cross or **Delete** removes a clip. Use the up and down buttons or **Ctrl+Up / Ctrl+Down** to rearrange clips. **Ctrl+Z** undoes edits, including adding files.
4. To take another section from a video, select its name above the preview and press **Ctrl+J**. This adds another full-length clip you can trim independently. Reset restores one full clip for each imported file.
5. Press **P** to review the active clip or **Shift+P** to preview all checked clips in export order. The timeline shows only the active source. The MP4 duration is the sum of the checked clips.
6. Leave **One video** selected and choose **Export video** to save one MP4. Choose **Separate files** for individual numbered clips. Saving leaves originals and existing files untouched.

For example, combine seconds 3–6 of one video, 1–4 of another and 2–5 of a third. With all three checked, the export lasts nine seconds. Uncheck the middle clip for a six-second edit. Its trim points are saved in the list until you close the editor.

**F1** opens the keyboard guide. Scroll over the timeline to zoom, use Shift+wheel to pan and press **0** to fit the full video. The [quick guide](GUIDE.txt) covers all controls.

## Choose a mode

| Mode | How it cuts | When to use it |
| --- | --- | --- |
| **Auto** | For one video, copies compatible H.264 or HEVC video and AAC audio from MP4 or MOV when the kept ranges align with keyframes. Otherwise it uses Precise. | The default after splitting. It combines adjacent ranges before exporting. |
| **Fast** | Copies the original compressed video and audio. Clip starts follow nearby keyframes. Adjacent cuts share a boundary. | Quick trims and long recordings where keyframe timing works. |
| **Precise** | Decodes and re-encodes the requested selection as H.264 video and AAC audio in MP4. | Short clips, exact scene changes and cuts between keyframes. |

Fast is available for a simple trim and separate files. The sidebar shows an amber keyframe time if the active start moves. The actual start can precede the selected frame. Audio packets and reordered frames can also extend the end. Auto copies whole audio packets when possible. **Use Precise and review the exported result when trimming sensitive material.** Output timing is limited by source frame and audio sample boundaries. The clip list is temporary. Export before closing.

## Formats and limits

- Common inputs include MP4, MOV, MKV, WebM, AVI and MPEG transport streams. The included engine decodes H.264, HEVC, VP8/VP9, MPEG-2/4, ProRes and other selected codecs. Some containers can hold unsupported codecs. AV1 preview and precise AV1 exports are unavailable.
- Fast uses MP4 or MOV for the corresponding source types, WebM for WebM and MKV for most other sources. It preserves the primary video stream and compatible audio streams. Chapters, subtitles, data, attached pictures and alternate video angles are omitted.
- Precise creates 8-bit 4:2:0 H.264 video using CRF 18 and the veryfast preset. Prefer Fast to retain the source bit depth and HDR. Precise does not perform HDR tone mapping.
- Preview plays the first audio track. Muting preview never removes audio from saved clips. The preview scales to the window and plays at up to 30 fps. Frame steps use nominal frame duration, so variable-rate footage can step unevenly.
- One edit supports up to 500 imported files and 500 clips. Imports run in batches. Only recently viewed thumbnail strips are cached. Cancelling an import preserves the previous edit. Cancelling an export removes unfinished temporary files and retains previously saved clips.
- For mixed videos, the first checked clip sets the output frame. Other shapes fit inside with black bars where needed. Rendered clips use even dimensions and square pixels. Different frame rates keep the original picture timing. When sources need conversion, the audio tracks are matched by position, rendered to 48 kHz stereo and padded with silence where absent. All-silent edits have no audio track. Auto can copy matching streams without conversion.
- For long edit lists, Precise renders groups of clips to limit decoder memory. Leave room beside the destination for temporary video and uncompressed audio. Video is encoded once. Play all previews groups of up to eight nonadjacent ranges, depending on video size. Playback may pause briefly between groups.

## Command line

Pass multiple paths to open all the files in one window. Use `--edit-many INPUT START END [INPUT START END ...]` for an editable list. Use `--assemble OUTPUT.mp4 INPUT START END [INPUT START END ...] [--precise]` to export immediately. Repeat an input path to use it more than once. Each time refers to its own source.

Use `--join INPUT OUTPUT.mp4 START END [START END ...] [--precise]` to save a single video in the order supplied. Use `--edit INPUT START END [START END ...]` to open the list in the editor. A single trim uses `--cut INPUT START END OUTPUT [--precise]`. Timed clips use `--split INPUT INTERVAL EXISTING_FOLDER [--precise]`. Times accept seconds, minutes and seconds, or hours, minutes and seconds, with up to three decimal places. End is an absolute source timestamp. Choose an output suffix matching the export format.

```powershell
.\VideoSlicer.exe "D:\Video\Day.mp4" "D:\Video\Evening.mov"
.\VideoSlicer.exe --edit-many "Day.mp4" 3 6 "Evening.mov" 1 4
.\VideoSlicer.exe --assemble "Highlights.mp4" "Day.mp4" 3 6 "Evening.mov" 1 4 "Day.mp4" 7 9 | Out-Null
.\VideoSlicer.exe --edit "D:\Video\Trip.mp4" 0 4 8 12
.\VideoSlicer.exe --join "D:\Video\Trip.mp4" "D:\Video\Edit.mp4" 0 4 8 12 | Out-Null
.\VideoSlicer.exe --cut "D:\Video\Trip.mp4" 12 37 "D:\Video\Highlights.mp4" | Out-Null
.\VideoSlicer.exe --split "D:\Video\Trip.mp4" 00:00:30 "D:\Video\Parts" --precise | Out-Null
```

Piping to Out-Null makes PowerShell wait for this Windows GUI executable. Inspect `$LASTEXITCODE` for completion. Code 0 means success, 2 means invalid arguments, 3 means input inspection failed and 4 means export failed.

## Build

Use PowerShell 7, Git for Windows, curl.exe and the Windows tar.exe. The first build verifies and extracts w64devkit and NASM into a scratch directory. A Git checkout downloads the pinned FFmpeg and x264 archives and verifies their SHA-256 digests. The complete source ZIP above already includes those archives. Use `-ToolsRoot` to specify a writable scratch path without spaces if the default temporary directory contains spaces. The project itself can be in a folder with spaces.

```powershell
.\build.ps1
.\build.ps1 -Test -Package
python tests\portable.py
python tests\benchmark.py
```

The first build compiles the engine if missing. Pass `-Engine` to rebuild the helper after editing `engine.sh` or `src/slicer_*.h`. The app builds into `dist`. Close the app before rebuilding it. Tests require Python 3 and use the standard library. They generate their own media. The optional demo scenes come from `tests/landscape.cpp` and `tests/scenes.cpp`.

The [validation notes](docs/validation.md) describe the checks. The [third-party notices](ThirdPartyNotices.txt) describe the bundled GPL media engine, its modifications and the corresponding source. Keep the source ZIP available alongside the binary ZIP if you share a build.

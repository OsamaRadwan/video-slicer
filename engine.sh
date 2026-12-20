#!/usr/bin/env bash
set -eu
root=$PWD
case "$root" in *" "*) echo "Use a scratch directory without spaces."; exit 1;; esac
export PATH="/usr/bin:$root/nasm-2.16.03:$root/w64devkit/bin:$PATH"
export TMPDIR="$root/tmp"
mkdir -p "$TMPDIR"
prefix=$(cygpath -m "$root/local")
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig"
jobs=${1:-4}
cd x264-31e19f92f00c7003fa115047ce50978bc98c3a0d
if ! test -f "$prefix/lib/libx264.a"; then
    test -f config.mak || bash ./configure --prefix="$prefix" --host=x86_64-w64-mingw32 --disable-cli --enable-static --bit-depth=8 --chroma-format=420 --disable-opencl
    make -j"$jobs" install-lib-static
fi
cd "$root/ffmpeg-8.1.4"
cp "$root/slicer_probe.h" "$root/slicer_batch.h" fftools/
if ! grep -q 'slicer_probe.h' fftools/ffmpeg.c; then
    sed -i '/^int main(int argc/i #include "slicer_probe.h"' fftools/ffmpeg.c
    sed -i '/^    init_dynload();/a\    if (argc >= 3 \&\& !strncmp(argv[1], "-slicer-", 8)) return slicer_probe(argc, argv);' fftools/ffmpeg.c
fi
# End a video stream copy at a shared GOP boundary even when B-frames
# cause that keyframe's decode timestamp to precede its presentation time.
if ! grep -q 'Slicer GOP boundary' fftools/ffmpeg_mux.c; then
    sed -i '/^    if (of->recording_time != INT64_MAX \&\&$/i\    /* Slicer GOP boundary */\n    if (ms->streamcopy_started \&\& of->recording_time != INT64_MAX \&\&\n        ost->type == AVMEDIA_TYPE_VIDEO \&\& (pkt->flags \& AV_PKT_FLAG_KEY) \&\&\n        pkt->pts != AV_NOPTS_VALUE \&\& av_rescale_q(pkt->pts, pkt->time_base, AV_TIME_BASE_Q) >= of->recording_time + start_time - 1)\n        return AVERROR_EOF;\n' fftools/ffmpeg_mux.c
fi
if ! test -f ffbuild/config.mak; then
    bash ./configure --arch=x86_64 --target-os=mingw32 --cc=gcc --cxx=g++ --pkg-config=pkg-config --disable-autodetect --disable-network --disable-doc --disable-debug --disable-ffplay --disable-ffprobe --disable-avdevice --disable-everything --enable-small --enable-gpl --enable-libx264 \
    --enable-protocol=file,pipe \
    --enable-demuxer=mov,matroska,avi,mpegts,mpegps,flv,asf,ogg,aac,mp3,wav,rawvideo,pcm_s16le,concat \
    --enable-muxer=mp4,mov,matroska,webm,avi,mpegts,rawvideo,pcm_s16le,null,framecrc,framemd5,hash \
    --enable-parser=aac,aac_latm,ac3,av1,dca,flac,h264,hevc,mjpeg,mpeg4video,mpegaudio,mpegvideo,opus,vorbis,vp8,vp9 \
    --enable-bsf=aac_adtstoasc,extract_extradata,h264_mp4toannexb,hevc_mp4toannexb,vp9_superframe,vp9_raw_reorder,av1_frame_merge,av1_frame_split \
    --enable-decoder=aac,aac_latm,ac3,eac3,alac,dca,flac,mp2,mp3,opus,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le,pcm_s16be,pcm_s24be,vorbis,wmav1,wmav2,h264,hevc,mjpeg,mpeg1video,mpeg2video,mpeg4,msmpeg4v3,prores,rawvideo,vp8,vp9,wmv1,wmv2,wmv3,vc1,flv,h263 \
    --enable-encoder=libx264,aac,pcm_s16le,rawvideo,wrapped_avframe,mpeg4,mpeg2video \
    --enable-filter=scale,format,fps,aresample,aformat,transpose,hflip,vflip,rotate,crop,pad,setsar,setpts,asetpts,trim,atrim,testsrc2,sine,color,anull,null,concat,apad,asettb,settb,anullsrc,select,aselect
fi
# GNU make writes the response file directly, avoiding command-length
# truncation of long object lists in a Windows shell.
sed -i 's/$(Q)echo \$\^ > \$@\.objs/$(file >$@.objs,$^)/' ffbuild/library.mak
make -s V=1 -j"$jobs" ffmpeg.exe

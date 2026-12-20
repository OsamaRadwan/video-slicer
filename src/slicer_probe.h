/*
 * Additional local-file inspection commands for the Video Slicer build of FFmpeg.
 * This file is released under GNU GPL v2 or later. See COPYING.GPLv2.
 */
#include <fcntl.h>
#include <io.h>
#include <shellapi.h>
#include "libavutil/display.h"
#include "libswscale/swscale.h"

static int slicer_rotation(const AVCodecParameters *p) {
    const AVPacketSideData *sd = av_packet_side_data_get(p->coded_side_data, p->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (sd && sd->size >= 9 * sizeof(int32_t)) {
        double angle = av_display_rotation_get((const int32_t *)sd->data);
        if (isfinite(angle)) return ((int)lround(-angle/90.0) + 4) % 4;
    }
    return 0;
}

static int64_t slicer_origin(AVFormatContext *f, AVStream *s) {
    if (f->start_time != AV_NOPTS_VALUE) return av_rescale_q(f->start_time, AV_TIME_BASE_Q, s->time_base);
    return s->start_time != AV_NOPTS_VALUE ? s->start_time : 0;
}

static int slicer_seek(AVFormatContext *f, AVStream *s, int64_t ms) {
    int64_t ts = av_rescale_q(ms, (AVRational){1,1000}, s->time_base) + slicer_origin(f,s);
    return av_seek_frame(f, s->index, ts, AVSEEK_FLAG_BACKWARD);
}

// Read the presentation time of the preceding decodable picture, including
// composition offsets in MP4 files. Never estimate it from the nominal GOP.
static int64_t slicer_key(AVFormatContext *f, AVStream *s, int64_t ms) {
    int64_t result = -1, back = 0;
    AVRational rate = av_guess_frame_rate(f,s,NULL);
    int64_t grace = rate.num>0 ? av_clip64(av_rescale(1000,rate.den,rate.num),1,40) : 1;
    int64_t target = ms+grace;
    AVPacket *pkt = av_packet_alloc();
    if (!ms) result = 0;
    // Unindexed containers such as transport streams may seek to an
    // arbitrary packet. Back up and scan forward if the first key is late.
    while (pkt && result<0) {
        int64_t from = FFMAX(0,target-back);
        if (slicer_seek(f,s,from)<0) {
            if (!from) break;
            back = back ? back*4 : 2000;
            continue;
        }
        for (int i=0; i<200000 && av_read_frame(f,pkt)>=0; i++) {
            if (pkt->stream_index == s->index && (pkt->flags & AV_PKT_FLAG_KEY) && pkt->pts != AV_NOPTS_VALUE) {
                int64_t pos = av_rescale_q(pkt->pts - slicer_origin(f,s), s->time_base, AV_TIME_BASE_Q);
                if (pos > target*1000) break;
                result = FFMAX(0,pos);
                if (!back) break;
            } else if (pkt->stream_index==s->index && pkt->dts!=AV_NOPTS_VALUE &&
                       av_rescale_q(pkt->dts-slicer_origin(f,s),s->time_base,AV_TIME_BASE_Q) > target*1000) {
                break;
            }
            av_packet_unref(pkt);
        }
        av_packet_unref(pkt);
        if (!from) {
            // Some transport streams begin with a negative decode timestamp
            // and cannot seek back to the first key. Reopen from the start.
            if (result<0) result=0;
            break;
        }
        if (back>=128000) break;
        back = back ? back*4 : 2000;
    }
    if (result>=0 && result<=grace*1000) result=0;
    av_packet_free(&pkt);
    return result;
}

static void slicer_strip(AVFormatContext *f, AVStream *s, int rotation) {
    enum { W=128, H=72, COUNT=14 };
    const AVCodec *codec = avcodec_find_decoder(s->codecpar->codec_id);
    AVCodecContext *ctx = codec ? avcodec_alloc_context3(codec) : NULL;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *pic = av_frame_alloc();
    struct SwsContext *sws = NULL;
    uint32_t tmp[W*H], tile[W*H] = {0};
    AVRational ar = av_guess_sample_aspect_ratio(f,s,NULL);
    double aspect = (double)s->codecpar->width / FFMAX(1,s->codecpar->height);
    int w,h;
    if (ar.num>0 && ar.den>0) aspect *= av_q2d(ar);
    if (rotation&1) aspect = 1.0 / aspect;
    w = av_clip((int)FFMIN(W, H*aspect+.5),1,W);
    h = av_clip((int)FFMIN(H, W/aspect+.5),1,H);
    if (!pkt || !pic || !ctx || avcodec_parameters_to_context(ctx,s->codecpar)<0) goto done;
    ctx->thread_count = 1;
    ctx->skip_loop_filter = AVDISCARD_ALL;
    ctx->lowres = FFMIN(2,codec->max_lowres);
    if (avcodec_open2(ctx,codec,NULL)<0) goto done;
    for (int n=0;n<COUNT;n++) {
        int64_t ms = av_rescale(f->duration, 2*n+1, COUNT*2000);
        int64_t target = slicer_origin(f,s) + av_rescale_q(ms, (AVRational){1,1000}, s->time_base);
        if (slicer_seek(f,s,ms) >= 0) {
            avcodec_flush_buffers(ctx);
            for (int i=0, pictures=0; i<1000; i++) {
                int end = av_read_frame(f,pkt)<0;
                if (end || pkt->stream_index==s->index) {
                    int r = avcodec_send_packet(ctx,end ? NULL : pkt);
                    av_packet_unref(pkt);
                    if (r<0 && r!=AVERROR(EAGAIN)) break;
                    if (avcodec_receive_frame(ctx,pic)>=0) {
                        int sw = (rotation&1) ? h : w, sh = (rotation&1) ? w : h;
                        uint8_t *dst[] = {(uint8_t*)tmp,NULL,NULL,NULL};
                        int lines[] = {sw*4,0,0,0};
                        // For short sequences avoid a strip of identical keyframes.
                        if (!end && f->duration<15000000 && pic->width<=1920 &&
                            pic->best_effort_timestamp < target && ++pictures<24) continue;
                        sws = sws_getCachedContext(sws,pic->width,pic->height,pic->format,sw,sh,
                                                   AV_PIX_FMT_BGRA,SWS_FAST_BILINEAR,NULL,NULL,NULL);
                        if (!sws || sws_scale(sws,(const uint8_t *const*)pic->data,pic->linesize,0,pic->height,dst,lines)<sh) break;
                        for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                            int j = rotation==0 ? y*w+x : rotation==1 ? (w-1-x)*h+y :
                                    rotation==2 ? (h-1-y)*w+w-1-x : x*h+h-1-y;
                            tile[((H-h)/2+y)*W+(W-w)/2+x] = tmp[j];
                        }
                        break;
                    }
                } else av_packet_unref(pkt);
                if (end) break;
            }
        }
        if (fwrite(tile,1,sizeof(tile),stdout)!=sizeof(tile)) break;
        fflush(stdout);
    }
done:
    sws_freeContext(sws);
    avcodec_free_context(&ctx);
    av_frame_free(&pic);
    av_packet_free(&pkt);
}

#include "slicer_batch.h"

static int slicer_read_one(int argc, char **argv, int count, wchar_t **args, int file) {
    AVFormatContext *f = NULL;
    AVDictionary *opts = NULL;
    int result = 1, vi = -1, ai = -1, audio = 0, r;
    char *path = slicer_path(args[file]);
    if (!path) goto done;
    av_dict_set(&opts,"protocol_whitelist","file",0);
    // The concat demuxer is only for private, generated join manifests.
    av_dict_set(&opts,"format_whitelist","mov,matroska,webm,avi,mpegts,mpeg,flv,asf,ogg",0);
    if (avformat_open_input(&f,path,NULL,&opts)<0 || avformat_find_stream_info(f,NULL)<0) goto done;
    for (unsigned i=0;i<f->nb_streams;i++) {
        AVStream *st = f->streams[i];
        if (st->codecpar->codec_type==AVMEDIA_TYPE_VIDEO && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC) && vi<0) vi=i;
        if (st->codecpar->codec_type==AVMEDIA_TYPE_AUDIO) {
            if (ai<0) ai=i;
            audio++;
        }
    }
    if (vi<0) goto done;
    AVStream *s=f->streams[vi];
    AVCodecParameters *p=s->codecpar;
    AVRational rate=av_guess_frame_rate(f,s,NULL), ar=av_guess_sample_aspect_ratio(f,s,NULL);
    // For mixed rates a stream's timestamp grid may be much faster than
    // the pictures (e.g. 120 Hz for a 24/30 fps edit). Show its average.
    int average=0;
    if (s->avg_frame_rate.num>0 && s->avg_frame_rate.den>0 && av_q2d(s->avg_frame_rate)<=1000 &&
        (rate.num<=0 || rate.den<=0 || fabs(av_q2d(rate)/av_q2d(s->avg_frame_rate)-1.0)>.015)) {
        rate=s->avg_frame_rate;
        average=1;
    }
    r=slicer_rotation(p);
    if (f->duration<=0 && s->duration>0) f->duration=av_rescale_q(s->duration,s->time_base,AV_TIME_BASE_Q);
    if (f->duration<=0 || p->width<=0 || p->height<=0) goto done;
    if (!strcmp(argv[1],"-slicer-batch") || !strcmp(argv[1],"-slicer-join") || !strcmp(argv[1],"-slicer-splice")) {
        if(count==argc) result=slicer_batch(f,vi,count,args,argv);
        goto done;
    } else if (!strcmp(argv[1],"-slicer-keys")) {
        for (int i=3; i<argc; i++) printf("%"PRId64"\n",slicer_key(f,s,strtoll(argv[i],NULL,10)));
    } else if (!strcmp(argv[1],"-slicer-strip")) {
        slicer_strip(f,s,r);
    } else {
        printf("%"PRId64" %d %d %d %d %d %d %d %d %d %d %s %s %d\n", f->duration,
                p->width,p->height,rate.num,rate.den,ar.num,ar.den,r,vi,ai,audio,
                avcodec_get_name(p->codec_id),f->iformat->name,average);
    }
    result=0;
done:
    av_free(path);
    av_dict_free(&opts);
    avformat_close_input(&f);
    return result;
}

static int slicer_probe(int argc, char **argv) {
    int count=0, result=1;
    wchar_t **args=CommandLineToArgvW(GetCommandLineW(),&count);
    av_log_set_level(AV_LOG_ERROR);
    _setmode(_fileno(stdout),_O_BINARY);
    if (!args || count<3)goto done;
    if (count>3 && !strcmp(argv[1],"-slicer-info")) {
        // One line per input, including failed opens. Reuse the process
        // while closing each file before opening the next one.
        for(int i=2;i<count;i++) {
            if (slicer_read_one(argc,argv,count,args,i))fputs("!\n",stdout);
            if (fflush(stdout))goto done;
        }
        result=0;
    } else result=slicer_read_one(argc,argv,count,args,2);
done:
    if(args)LocalFree(args);
    return result;
}

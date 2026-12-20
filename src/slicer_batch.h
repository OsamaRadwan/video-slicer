/*
 * Video Slicer fast MP4 path for FFmpeg. License: GNU GPL v2 or later.
 * Reuse the input demuxer for separate MP4 clips or one ordered sequence.
 * Unexpected streams, timestamps or mux failures fall back to the CLI.
 */
static char *slicer_path(const wchar_t *arg) {
    int n = WideCharToMultiByte(CP_UTF8,0,arg,-1,NULL,0,NULL,NULL);
    char *str = n>0 ? av_malloc(n) : NULL;
    if (str && !WideCharToMultiByte(CP_UTF8,0,arg,-1,str,n,NULL,NULL)) av_freep(&str);
    return str;
}

static int slicer_check_file(const char *path, int streams, int64_t length) {
    AVFormatContext *test = NULL;
    int ok = avformat_open_input(&test,path,NULL,NULL)>=0 &&
             avformat_find_stream_info(test,NULL)>=0 && test->duration>0 &&
             test->nb_streams==streams && llabs(test->duration-length)<300000;
    avformat_close_input(&test);
    return ok;
}

typedef struct SlicerSpan {
    int64_t start, length;
    const wchar_t *input;
} SlicerSpan;

// Only copy compressed packets across files when they can be decoded with
// the same MP4 sample descriptions, stream order and display geometry.
static int slicer_compatible(AVFormatContext *first, AVFormatContext *next, int vi) {
    if (first->nb_streams!=next->nb_streams || strncmp(next->iformat->name,"mov",3)) return 0;
    for (unsigned i=0;i<first->nb_streams;i++) {
        AVStream *x=first->streams[i], *y=next->streams[i];
        AVCodecParameters *a=x->codecpar, *b=y->codecpar;
        if (a->codec_type!=b->codec_type) return 0;
        if (i!=vi && a->codec_type!=AVMEDIA_TYPE_AUDIO) continue;
        if (a->codec_id!=b->codec_id || a->codec_tag!=b->codec_tag ||
            a->extradata_size<=0 || a->extradata_size!=b->extradata_size ||
            memcmp(a->extradata,b->extradata,a->extradata_size) ||
            a->format!=b->format || a->profile!=b->profile) return 0;
        if (i==vi) {
            if (a->width!=b->width || a->height!=b->height ||
                a->color_range!=b->color_range || a->color_space!=b->color_space ||
                a->color_trc!=b->color_trc || a->color_primaries!=b->color_primaries ||
                a->field_order!=b->field_order || a->video_delay!=b->video_delay ||
                (y->disposition & AV_DISPOSITION_ATTACHED_PIC) ||
                av_cmp_q(av_guess_frame_rate(first,x,NULL),av_guess_frame_rate(next,y,NULL)) ||
                av_cmp_q(av_guess_sample_aspect_ratio(first,x,NULL),av_guess_sample_aspect_ratio(next,y,NULL)))
                return 0;
            const AVPacketSideData *ma=av_packet_side_data_get(a->coded_side_data,a->nb_coded_side_data,AV_PKT_DATA_DISPLAYMATRIX);
            const AVPacketSideData *mb=av_packet_side_data_get(b->coded_side_data,b->nb_coded_side_data,AV_PKT_DATA_DISPLAYMATRIX);
            if (!!ma!=!!mb || (ma && (ma->size!=mb->size || memcmp(ma->data,mb->data,ma->size)))) return 0;
        } else if (a->sample_rate!=b->sample_rate || a->frame_size!=b->frame_size ||
                   av_channel_layout_compare(&a->ch_layout,&b->ch_layout)) return 0;
    }
    return 1;
}

static AVFormatContext *slicer_open_next(const wchar_t *name,AVFormatContext *first,int vi) {
    AVFormatContext *ctx=NULL;
    AVDictionary *opts=NULL;
    char *path=slicer_path(name);
    av_dict_set(&opts,"protocol_whitelist","file",0);
    av_dict_set(&opts,"format_whitelist","mov",0);
    if (!path || avformat_open_input(&ctx,path,NULL,&opts)<0 ||
        avformat_find_stream_info(ctx,NULL)<0 || !slicer_compatible(first,ctx,vi))
        avformat_close_input(&ctx);
    av_dict_free(&opts);
    av_free(path);
    return ctx;
}

static int slicer_boundaries(AVFormatContext *f,int vi,int64_t a,int64_t b,SlicerSpan *span) {
    if (f->duration<=0 || f->duration>36000000000000LL ||
        a<0 || b<=a || b>(f->duration+500)/1000) return 0;
    int64_t start=a?slicer_key(f,f->streams[vi],a):0;
    int64_t end=b==(f->duration+500)/1000 ? f->duration : slicer_key(f,f->streams[vi],b);
    if (start<0 || end<=start || llabs(start-a*1000)>500 || llabs(end-b*1000)>500) return 0;
    *span=(SlicerSpan){start,end-start,NULL};
    return 1;
}

// Timestamp offsets are measured from the source clock for each stream.
// One cumulative clock prevents rounding error from growing over many cuts.
static int slicer_append(AVFormatContext *f, int vi, AVFormatContext *out, const int *index,
                         SlicerSpan span, int64_t offset, int strict, int64_t *audio_frames) {
    int64_t start=span.start, length=span.length;
    AVStream *s = f->streams[vi];
    AVPacket *pkt = av_packet_alloc();
    int started[32]={0}, ended[32]={0};
    int remaining=0, ok=0;
    int64_t pts_start[32], report=0;
    int64_t seek = slicer_origin(f,s) + av_rescale_q(start, AV_TIME_BASE_Q, s->time_base);
    if (!pkt || av_seek_frame(f,vi,seek,AVSEEK_FLAG_BACKWARD)<0) goto done;
    for (unsigned i=0;i<f->nb_streams;i++) {
        AVStream *in = f->streams[i];
        if(index[i]<0) continue;
        pts_start[i]=slicer_origin(f,in) + av_rescale_q(start,AV_TIME_BASE_Q,in->time_base);
        remaining++;
    }
    while (remaining>0) {
        int r=av_read_frame(f,pkt);
        int i;
        int64_t pts,dts;
        AVStream *in;
        if (r==AVERROR_EOF) break;
        if (r<0) goto done;
        i=pkt->stream_index;
        if (i<0 || i>=32) goto done;
        if (index[i]<0 || ended[i]) {av_packet_unref(pkt);continue;}
        in=f->streams[i];
        if (strict && av_packet_get_side_data(pkt,AV_PKT_DATA_NEW_EXTRADATA,NULL)) goto done;
        if (pkt->pts==AV_NOPTS_VALUE || pkt->dts==AV_NOPTS_VALUE || (pkt->flags&AV_PKT_FLAG_CORRUPT)) goto done;
        pkt->pts-=pts_start[i];
        pkt->dts-=pts_start[i];
        pts=av_rescale_q(pkt->pts,in->time_base,AV_TIME_BASE_Q);
        dts=av_rescale_q(pkt->dts,in->time_base,AV_TIME_BASE_Q);
        if (dts>=length || ((pkt->flags&AV_PKT_FLAG_KEY) && pts>=length-1)) {
            ended[i]=1;remaining--;
            av_packet_unref(pkt);continue;
        }
        if (!started[i]) {
            if (pts<0 || (i==vi && !(pkt->flags&AV_PKT_FLAG_KEY))) {
                av_packet_unref(pkt);continue;
            }
            if (i==vi && pts>(strict ? 1000 : 100000)) goto done;
            started[i]=1;
        }
        if (strict && i==vi && (pts<0 || pts>=length)) goto done;
        if (strict && i!=vi) {
            // Compressed AAC packets are indivisible. Rounding each range
            // independently would add up to a packet of drift at every join.
            // Use one sample clock for the entire output, separately per track.
            AVCodecParameters *par=in->codecpar;
            AVRational frame={par->frame_size,par->sample_rate};
            if (frame.num<=0 || frame.den<=0) goto done;
            int64_t target=av_rescale_q(offset+length,AV_TIME_BASE_Q,frame);
            if (audio_frames[i]>=target) {
                ended[i]=1;remaining--;
                av_packet_unref(pkt);continue;
            }
            int64_t clock=av_rescale_q(audio_frames[i],frame,AV_TIME_BASE_Q);
            // Delays, gaps or unusual packetization require an accurate render.
            if (llabs(clock-offset-pts)>av_rescale_q(2,frame,AV_TIME_BASE_Q)) goto done;
            pkt->dts=pkt->pts=av_rescale_q(audio_frames[i],frame,in->time_base)
                                -av_rescale_q(offset,AV_TIME_BASE_Q,in->time_base);
            pkt->duration=av_rescale_q(1,frame,in->time_base);
            audio_frames[i]++;
        }
        if (i==vi && dts-report>=1000000) {
            printf("P %"PRId64"\n",offset+dts);fflush(stdout);
            report=dts;
        }
        pkt->stream_index=index[i];pkt->pos=-1;
        av_packet_rescale_ts(pkt,in->time_base,out->streams[index[i]]->time_base);
        int64_t shift=av_rescale_q(offset,AV_TIME_BASE_Q,out->streams[index[i]]->time_base);
        pkt->pts+=shift;pkt->dts+=shift;
        if (av_interleaved_write_frame(out,pkt)<0) goto done;
    }
    for (unsigned i=0;i<f->nb_streams;i++) {
        if(index[i]<0) continue;
        if(!started[i]) goto done;
        if(strict && i!=vi) {
            AVCodecParameters *par=f->streams[i]->codecpar;
            AVRational frame={par->frame_size,par->sample_rate};
            if (audio_frames[i]+1<av_rescale_q(offset+length,AV_TIME_BASE_Q,frame)) goto done;
        }
    }
    ok=1;
done:
    av_packet_free(&pkt);
    return ok;
}

static int slicer_remux(AVFormatContext *f, int vi, const char *path, const SlicerSpan *spans, int n, int strict) {
    AVFormatContext *out=NULL;
    AVFormatContext *other=NULL;
    const wchar_t *other_name=NULL;
    int index[32],ok=0;
    int64_t audio_frames[32]={0};
    int64_t offset=0;
    if (f->nb_streams>32 || avformat_alloc_output_context2(&out,NULL,"mp4",path)<0 || !out) goto done;
    for (unsigned i=0;i<f->nb_streams;i++) {
        AVStream *in = f->streams[i], *st;
        index[i]=-1;
        if (i!=vi && in->codecpar->codec_type!=AVMEDIA_TYPE_AUDIO) continue;
        st=avformat_new_stream(out,NULL);
        if (!st || avcodec_parameters_copy(st->codecpar,in->codecpar)<0) goto done;
        st->time_base=in->time_base;
        st->avg_frame_rate=in->avg_frame_rate;
        st->sample_aspect_ratio=in->sample_aspect_ratio;
        st->disposition=in->disposition;
        av_dict_copy(&st->metadata,in->metadata,0);
        index[i]=st->index;
    }
    av_dict_copy(&out->metadata,f->metadata,0);
    if (avio_open(&out->pb,path,AVIO_FLAG_WRITE)<0 || avformat_write_header(out,NULL)<0) goto done;
    for (int i=0;i<n;i++) {
        SlicerSpan part=spans[i];
        AVFormatContext *input=f;
        if (part.input) {
            // Hold at most the first source and one extra open demuxer.
            if (wcscmp(part.input,spans[0].input)) {
                if (!other_name || wcscmp(other_name,part.input)) {
                    avformat_close_input(&other);
                    other=slicer_open_next(part.input,f,vi);
                    if (!other) goto done;
                    other_name=part.input;
                }
                input=other;
            }
            if (!slicer_boundaries(input,vi,part.start,part.length,&part)) goto done;
        }
        if (!slicer_append(input,vi,out,index,part,offset,strict,audio_frames)) goto done;
        offset+=part.length;
        if(strict){printf("P %"PRId64"\n",offset);fflush(stdout);}
    }
    if (av_write_trailer(out)<0 || avio_closep(&out->pb)<0) goto done;
    ok=slicer_check_file(path,out->nb_streams,offset);
done:
    avformat_close_input(&other);
    if (out) avio_closep(&out->pb);
    avformat_free_context(out);
    return ok;
}

static int slicer_batch(AVFormatContext *f,int vi,int count,wchar_t **args,char **ascii) {
    enum AVCodecID codec=f->streams[vi]->codecpar->codec_id;
    if (count<6 || f->nb_streams>32 || strncmp(f->iformat->name,"mov",3) ||
        (codec!=AV_CODEC_ID_H264 && codec!=AV_CODEC_ID_HEVC))return 1;
    for (unsigned i=0;i<f->nb_streams;i++) {
        AVCodecParameters *p=f->streams[i]->codecpar;
        if (p->codec_type==AVMEDIA_TYPE_AUDIO && p->codec_id!=AV_CODEC_ID_AAC)return 1;
    }
    if (!strcmp(ascii[1],"-slicer-splice")) {
        // input1, temporary output, start1, end1, input2, start2, end2, ...
        SlicerSpan spans[500];
        int n=(count-3)/3;
        if ((count-3)%3 || n<2 || n>500) return 1;
        for (int i=0;i<n;i++) {
            spans[i]=(SlicerSpan){strtoll(ascii[4+i*3],NULL,10),strtoll(ascii[5+i*3],NULL,10),
                                  args[i?3+i*3:2]};
        }
        char *path=slicer_path(args[3]);
        int ok=path && strstr(path,"\\.slicer-") && slicer_remux(f,vi,path,spans,n,1);
        av_free(path);
        return ok?0:1;
    }
    if (!strcmp(ascii[1],"-slicer-join")) {
        SlicerSpan spans[500];
        int n=(count-4)/2;
        if (count%2 || n<1 || n>500 || f->duration>36000000000000LL) return 1;
        // Never reintroduce discarded footage to reach a keyframe. Signal
        // that a frame-accurate render is needed if a cut is not aligned.
        for (int i=0;i<n;i++) {
            int64_t a=strtoll(ascii[4+i*2],NULL,10), b=strtoll(ascii[5+i*2],NULL,10);
            if (!slicer_boundaries(f,vi,a,b,&spans[i])) return 2;
        }
        char *path=slicer_path(args[3]);
        int ok=path && strstr(path,"\\.slicer-") && slicer_remux(f,vi,path,spans,n,1);
        av_free(path);
        return ok?0:1;
    }
    if ((count-3)%3) return 1;
    for (int i=3;i<count;i+=3) {
        int64_t start=strtoll(ascii[i],NULL,10), length=strtoll(ascii[i+1],NULL,10);
        char *path=slicer_path(args[i+2]);
        int ok=path && strstr(path,"\\.slicer-") && start>=0 && length>0 &&
            start<=f->duration && length<=f->duration+1000 &&
            slicer_remux(f,vi,path,&(SlicerSpan){start,length,NULL},1,0);
        av_free(path);
        if (!ok)return 1;
        printf("D %d\n",(i-3)/3);fflush(stdout);
    }
    return 0;
}

#!/bin/sh
# ffmpeg réduit à ce dont ViceTV se sert : lire YouTube et Twitch, sortir de l'image brute et du son brut.
PKG_CONFIG_LIBDIR=$PRE/lib/pkgconfig ./configure --arch=x86_64 --target-os=mingw32 --cross-prefix=x86_64-w64-mingw32- --pkg-config=pkg-config --pkg-config-flags=--static \
 --disable-everything --disable-autodetect --disable-doc --disable-ffplay --disable-ffprobe --disable-avdevice --disable-debug --disable-shared --enable-static \
 --enable-w32threads --enable-schannel --enable-libdav1d --enable-d3d11va --enable-dxva2 \
 --enable-protocol=file,pipe,http,https,tcp,tls,crypto,data,hls,httpproxy \
 --enable-demuxer=hls,mov,matroska,mpegts,aac,mp3,flv,ogg,wav --enable-muxer=rawvideo,pcm_s16le,null \
 --enable-decoder=h264,hevc,vp8,vp9,av1,libdav1d,mpeg4,aac,aac_latm,opus,vorbis,mp3,mp3float,flac,ac3,pcm_s16le --enable-encoder=rawvideo,pcm_s16le,wrapped_avframe \
 --enable-parser=h264,hevc,vp8,vp9,av1,aac,aac_latm,opus,vorbis,mpegaudio,flac,mpeg4video --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc,extract_extradata,vp9_superframe,vp9_superframe_split,av1_frame_split,av1_frame_merge,null \
 --enable-filter=fps,scale,pad,format,aresample,aformat,null,anull,setpts,asetpts,color,testsrc,sine --enable-hwaccel=h264_d3d11va,h264_d3d11va2,hevc_d3d11va,hevc_d3d11va2,vp9_d3d11va,vp9_d3d11va2,av1_d3d11va,av1_d3d11va2 \
 --extra-ldflags="-static" --extra-libs="-static"

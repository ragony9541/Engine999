#include "Cinema.h"
#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QDataStream>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <stdexcept>
#include <cmath>
#include <Windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

namespace cinema {
using Microsoft::WRL::ComPtr;
static void check(HRESULT hr){
 if(FAILED(hr))throw std::runtime_error(QString("Media Foundation error 0x%1. Check the video codec and file.").arg(quint32(hr),8,16,QChar('0')).toStdString());
}
QImage titleCard(const QString& text){
 if(text.trimmed().isEmpty()||text.size()>256)throw std::runtime_error("Enter 1 to 256 characters.");
 QFont font("Malgun Gothic");font.setPixelSize(160);font.setBold(true);
 auto rect=QFontMetrics(font).boundingRect(QRect(0,0,8000,8000),Qt::AlignCenter,text);
 if(rect.width()>8000||rect.height()>8000)throw std::runtime_error("Title too large.");
 QImage image(rect.width()+120,rect.height()+80,QImage::Format_RGB32);
 image.fill(QColor(16,21,31));QPainter painter(&image);
 painter.setFont(font);painter.setPen(Qt::white);painter.drawText(image.rect(),Qt::AlignCenter,text);
 painter.end();return image;
}
void saveCard(const QImage& image,const QString& file){
 if(image.isNull())throw std::runtime_error("Cannot read image.");
 QBuffer png;png.open(QIODevice::WriteOnly);
 if(!image.save(&png,"PNG"))throw std::runtime_error("PNG encoding failed.");
 float x=.5f*image.width()/image.height();
 QByteArray bin;QDataStream b(&bin,QIODevice::WriteOnly);b.setByteOrder(QDataStream::LittleEndian);
 b.setFloatingPointPrecision(QDataStream::SinglePrecision);
 for(float v:{-x,-.5f,0.f,x,-.5f,0.f,x,.5f,0.f,-x,.5f,0.f})b<<v;
 for(int i=0;i<4;++i)b<<0.f<<0.f<<1.f;
 for(float v:{0.f,1.f,1.f,1.f,1.f,0.f,0.f,0.f})b<<v;
 for(int i:{0,1,2,0,2,3})b<<quint16(i);
 bin.append(png.data());while(bin.size()%4)bin.append(char(0));
 QByteArray json=QString::fromLatin1(R"({
 "asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],
 "meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"TEXCOORD_0":2},"indices":3,"material":0}]}],
 "materials":[{"doubleSided":true,"pbrMetallicRoughness":{"baseColorTexture":{"index":0},"metallicFactor":0,"roughnessFactor":0.85}}],
 "textures":[{"source":0}],"images":[{"bufferView":4,"mimeType":"image/png"}],
 "buffers":[{"byteLength":%1}],"bufferViews":[{"buffer":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},
 {"buffer":0,"byteOffset":96,"byteLength":32},{"buffer":0,"byteOffset":128,"byteLength":12},{"buffer":0,"byteOffset":140,"byteLength":%2}],
 "accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[-%3,-0.5,0],"max":[%3,0.5,0]},
 {"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5126,"count":4,"type":"VEC2"},
 {"bufferView":3,"componentType":5123,"count":6,"type":"SCALAR"}]})").arg(bin.size()).arg(png.size()).arg(x,0,'g',9).toLatin1();
 while(json.size()%4)json.append(' ');
 QFile out(file);if(!out.open(QIODevice::WriteOnly|QIODevice::NewOnly))throw std::runtime_error("Choose a new writable GLB file.");
 QDataStream stream(&out);stream.setByteOrder(QDataStream::LittleEndian);
 stream<<quint32(0x46546c67)<<quint32(2)<<quint32(28+json.size()+bin.size())<<quint32(json.size())<<quint32(0x4e4f534a);
 stream.writeRawData(json.constData(),int(json.size()));stream<<quint32(bin.size())<<quint32(0x004e4942);
 stream.writeRawData(bin.constData(),int(bin.size()));
 if(stream.status()!=QDataStream::Ok||!out.flush()){out.remove();throw std::runtime_error("GLB write failed.");}
}

int decode(const QString& file,const QString& output,int fps,const std::atomic_bool& cancel){
 QDir dir(output);
 if(!dir.exists()||!dir.isEmpty()||fps<10||fps>120)throw std::runtime_error("Choose an empty frame folder and valid FPS.");
 check(CoInitializeEx(nullptr,COINIT_MULTITHREADED));
 struct Com{~Com(){CoUninitialize();}} com;
 check(MFStartup(MF_VERSION));struct Media{~Media(){MFShutdown();}} media;
 ComPtr<IMFAttributes> options;check(MFCreateAttributes(&options,1));
 check(options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING,TRUE));
 ComPtr<IMFSourceReader> reader;
 check(MFCreateSourceReaderFromURL(QDir::toNativeSeparators(file).toStdWString().c_str(),options.Get(),&reader));
 constexpr DWORD video=MF_SOURCE_READER_FIRST_VIDEO_STREAM;
 check(reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS,FALSE));check(reader->SetStreamSelection(video,TRUE));
 ComPtr<IMFMediaType> type;check(MFCreateMediaType(&type));check(type->SetGUID(MF_MT_MAJOR_TYPE,MFMediaType_Video));
 check(type->SetGUID(MF_MT_SUBTYPE,MFVideoFormat_RGB32));check(reader->SetCurrentMediaType(video,nullptr,type.Get()));
 ComPtr<IMFMediaType> actual;check(reader->GetCurrentMediaType(video,&actual));
 UINT32 w=0,h=0;check(MFGetAttributeSize(actual.Get(),MF_MT_FRAME_SIZE,&w,&h));
 if(!w||!h||w>16384||h>16384)throw std::runtime_error("Unsupported video size.");
 UINT32 rate=0,den=0;MFGetAttributeRatio(actual.Get(),MF_MT_FRAME_RATE,&rate,&den);
 LONGLONG origin=0,until=0;int n=0;QImage previous;
 auto emitUntil=[&](LONGLONG end){
  while(qint64(n)*10000000<end*fps){
   if(cancel)throw std::runtime_error("Decode cancelled. Partial frames remain in the selected folder.");
   if(n>=999999||!previous.save(dir.filePath(QString("frame_%1.png").arg(n,6,10,QChar('0')))))
    throw std::runtime_error("Frame write failed.");
   ++n;
  }
 };
 for(;;){
  DWORD flags=0;LONGLONG time=0;ComPtr<IMFSample> sample;
  check(reader->ReadSample(video,0,nullptr,&flags,&time,&sample));
  if(flags&MF_SOURCE_READERF_ERROR)throw std::runtime_error("Video decode error.");
  if(flags&MF_SOURCE_READERF_ENDOFSTREAM)break;
  if(!sample)continue;
  if(previous.isNull())origin=time;else emitUntil(time-origin);
  LONGLONG duration=0;sample->GetSampleDuration(&duration);
  until=time-origin+(duration>0?duration:10000000LL*(rate?den:1)/(rate?rate:fps));
  ComPtr<IMFMediaBuffer> buffer;check(sample->ConvertToContiguousBuffer(&buffer));
  QImage image(int(w),int(h),QImage::Format_RGB32);
  if(image.isNull())throw std::runtime_error("Video frame allocation failed.");
  ComPtr<IMF2DBuffer> plane;BYTE* data=nullptr;LONG pitch=0;
  if(SUCCEEDED(buffer.As(&plane))){
   check(plane->Lock2D(&data,&pitch));
   if(std::abs(pitch)<int(w*4)){plane->Unlock2D();throw std::runtime_error("Invalid video stride.");}
   for(UINT y=0;y<h;++y)memcpy(image.scanLine(y),data+ptrdiff_t(y)*pitch,w*4);
   plane->Unlock2D();
  }else{
   DWORD length=0;check(buffer->Lock(&data,nullptr,&length));
   pitch=LONG(MFGetAttributeUINT32(actual.Get(),MF_MT_DEFAULT_STRIDE,UINT32(-LONG(w*4))));
   if(std::abs(pitch)<int(w*4)||quint64(std::abs(pitch))*h>length){buffer->Unlock();throw std::runtime_error("Invalid RGB frame.");}
   if(pitch<0)data+=ptrdiff_t(h-1)*(-pitch);
   for(UINT y=0;y<h;++y)memcpy(image.scanLine(y),data+ptrdiff_t(y)*pitch,w*4);
   buffer->Unlock();
  }
  previous=std::move(image);
 }
 if(previous.isNull())throw std::runtime_error("No video frames.");
 emitUntil(until);
 QFile info(dir.filePath("fps.txt"));auto value=QByteArray::number(fps);
 if(!info.open(QIODevice::WriteOnly)||info.write(value)!=value.size()||!info.flush())throw std::runtime_error("Cannot save frame rate.");
 return n;
}
}

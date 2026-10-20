#define NOMINMAX
#include "GamePackage.h"
#include <windows.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>

namespace e999::package {
namespace {
constexpr std::uint32_t Chunk=4*1024*1024,MaxFiles=100000;
constexpr std::uint64_t FooterSize=56;
constexpr char ArchiveMagic[8]={'E','9','9','9','D','A','T','1'},FooterMagic[8]={'E','9','9','9','E','X','E','1'};
void Require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
class Hash {
 BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE handle=nullptr;
public:
 Hash(){Require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"SHA256 unavailable.");if(BCryptCreateHash(algorithm,&handle,nullptr,0,nullptr,0,0)<0){BCryptCloseAlgorithmProvider(algorithm,0);throw std::runtime_error("SHA256 creation failed.");}}
 ~Hash(){if(handle)BCryptDestroyHash(handle);if(algorithm)BCryptCloseAlgorithmProvider(algorithm,0);}
 void Add(const void* data,std::size_t size){Require(size<=0xffffffffu&&BCryptHashData(handle,(PUCHAR)data,ULONG(size),0)>=0,"SHA256 update failed.");}
 Digest Finish(){Digest result{};Require(BCryptFinishHash(handle,result.data(),ULONG(result.size()),0)>=0,"SHA256 completion failed.");return result;}
};
struct Codec {
 COMPRESSOR_HANDLE compressor=nullptr;DECOMPRESSOR_HANDLE decompressor=nullptr;
 Codec(bool compress){Require(compress?CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&compressor):CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF,nullptr,&decompressor),"Windows compression API unavailable.");}
 ~Codec(){if(compressor)CloseCompressor(compressor);if(decompressor)CloseDecompressor(decompressor);}
};
void Bytes(std::istream& s,void* p,std::size_t n){s.read(static_cast<char*>(p),std::streamsize(n));Require(bool(s),"Truncated package.");}
void Bytes(std::ostream& s,const void* p,std::size_t n){s.write(static_cast<const char*>(p),std::streamsize(n));Require(bool(s),"Package write failed (check free disk space).");}
template<class T>T Value(std::istream& s){T v{};Bytes(s,&v,sizeof(v));return v;}
template<class T>void Value(std::ostream& s,T v){Bytes(s,&v,sizeof(v));}
std::uint64_t Position(std::istream& s){auto p=s.tellg();Require(p>=0,"Package offset failed.");return std::uint64_t(p);}
Digest HashRange(std::istream& s,std::uint64_t start,std::uint64_t length){s.clear();s.seekg(std::streamoff(start));Hash hash;std::vector<char> buffer(Chunk);while(length){auto n=std::size_t(std::min<std::uint64_t>(length,Chunk));Bytes(s,buffer.data(),n);hash.Add(buffer.data(),n);length-=n;}return hash.Finish();}
std::wstring Key(const std::string& name){auto key=Wide(name);for(auto& c:key)c=wchar_t(towupper(c));return key;}
void Tick(const Progress& progress,std::size_t done,std::size_t total,const std::string& name){if(progress&&!progress(done,total,name))throw std::runtime_error("Export cancelled.");}
// Creates every missing folder; each component is checked through its extended-length (\\?\) name, so
// destinations deeper than MAX_PATH work and no component may be a link or junction.
void Directory(const std::filesystem::path& directory){
 auto text=directory.wstring();if(text.rfind(L"\\\\?\\",0)==0)text.erase(0,4);
 auto absolute=std::filesystem::absolute(std::filesystem::path(text)).lexically_normal();auto path=absolute.root_path();
 for(auto& part:absolute.relative_path()){if(part.empty())continue;path/=part;const auto extended=L"\\\\?\\"+path.wstring();auto attributes=GetFileAttributesW(extended.c_str());
  if(attributes==INVALID_FILE_ATTRIBUTES){if(!CreateDirectoryW(extended.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)throw std::runtime_error("Cannot create folder "+Utf8(path)+".");attributes=GetFileAttributesW(extended.c_str());}
  Require(attributes!=INVALID_FILE_ATTRIBUTES&&(attributes&FILE_ATTRIBUTE_DIRECTORY)&&!(attributes&FILE_ATTRIBUTE_REPARSE_POINT),"Package destination contains a link or junction.");}
}
bool Matches(const std::filesystem::path& file,const Entry& entry){
 auto attributes=GetFileAttributesW(file.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return false;
 Require(!(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)),"Package cache contains a link or invalid file.");
 if(std::filesystem::file_size(file)!=entry.size)return false;std::ifstream input(file,std::ios::binary);return input&&HashRange(input,0,entry.size)==entry.hash;
}
}
std::wstring Wide(const std::string& text){Require(text.size()<=32768,"Package path is too long.");int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0);Require(n>0,"Invalid UTF-8 package path.");std::wstring result(n,0);MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),n);return result;}
std::string Utf8(const std::filesystem::path& path){auto text=path.generic_wstring();int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),nullptr,0,nullptr,nullptr);Require(n>0,"Invalid package path.");std::string result(n,0);WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),int(text.size()),result.data(),n,nullptr,nullptr);return result;}
std::string Hex(const Digest& digest){const char* alphabet="0123456789abcdef";std::string result;for(auto b:digest){result+=alphabet[b>>4];result+=alphabet[b&15];}return result;}
bool SafeName(const std::string& name){
 try {auto wide=Wide(name);if(wide.empty()||wide.front()==L'/'||wide.find_first_of(L"\\:*?\"<>|")!=std::wstring::npos)return false;
 std::size_t begin=0;while(begin<wide.size()){auto end=wide.find(L'/',begin);auto part=wide.substr(begin,end==std::wstring::npos?wide.size()-begin:end-begin);if(part.empty()||part==L"."||part==L".."||part.back()==L'.'||part.back()==L' ')return false;for(auto c:part)if(c<32)return false;auto stem=part.substr(0,part.find(L'.'));for(auto& c:stem)c=wchar_t(towupper(c));if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||(stem.size()==4&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT")&&stem[3]>=L'0'&&stem[3]<=L'9'))return false;if(end==std::wstring::npos)return true;begin=end+1;}return false;
 }catch(...){return false;}
}
void Build(const std::filesystem::path& launcher,const std::vector<Source>& files,const std::filesystem::path& destination,const Progress& progress){
 Require(!files.empty()&&files.size()<=MaxFiles,"Invalid package file count.");std::set<std::wstring> names;
 auto output=std::filesystem::absolute(destination).lexically_normal();Require(output!=std::filesystem::absolute(launcher).lexically_normal(),"Choose a separate game output file.");
 for(auto& file:files){Require(SafeName(file.name)&&names.insert(Key(file.name)).second,"Duplicate or unsafe package path.");Require(output!=std::filesystem::absolute(file.file).lexically_normal(),"Game output would overwrite a project/runtime file.");auto attributes=GetFileAttributesW(file.file.c_str());Require(attributes!=INVALID_FILE_ATTRIBUTES&&!(attributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)),"Missing package source or unsupported link.");}
 Require(std::filesystem::is_regular_file(launcher),"GameLauncher.exe is missing. Build the Release tools first.");
 std::filesystem::create_directories(output.parent_path());wchar_t temporary[MAX_PATH]{};Require(GetTempFileNameW(output.parent_path().c_str(),L"e99",0,temporary)!=0,"Cannot create export temporary file.");auto staging=std::filesystem::path(temporary);
 try {
  std::fstream stream(staging,std::ios::in|std::ios::out|std::ios::binary|std::ios::trunc);Require(bool(stream),"Cannot create package.");std::ifstream stub(launcher,std::ios::binary);std::vector<char> raw(Chunk),packed(Chunk+65536);
  while(stub){stub.read(raw.data(),std::streamsize(raw.size()));auto n=stub.gcount();if(n)Bytes(static_cast<std::ostream&>(stream),raw.data(),std::size_t(n));}Require(!stub.bad(),"Cannot read launcher.");auto start=std::uint64_t(stream.tellp());
  Bytes(static_cast<std::ostream&>(stream),ArchiveMagic,8);Value<std::uint32_t>(stream,std::uint32_t(files.size()));Codec codec(true);
  for(std::size_t i=0;i<files.size();++i){auto& file=files[i];Tick(progress,i,files.size(),file.name);auto size=std::filesystem::file_size(file.file);Value<std::uint32_t>(stream,std::uint32_t(file.name.size()));Bytes(static_cast<std::ostream&>(stream),file.name.data(),file.name.size());Value<std::uint64_t>(stream,size);auto hashPosition=stream.tellp();Digest empty{};Bytes(static_cast<std::ostream&>(stream),empty.data(),empty.size());Hash hash;std::ifstream source(file.file,std::ios::binary);Require(bool(source),"Cannot read package source.");auto remaining=size;
   while(remaining){Tick(progress,i,files.size(),file.name);auto n=std::uint32_t(std::min<std::uint64_t>(remaining,Chunk));Bytes(source,raw.data(),n);hash.Add(raw.data(),n);SIZE_T compressed=0;BOOL ok=Compress(codec.compressor,raw.data(),n,packed.data(),packed.size(),&compressed);Require(ok!=FALSE,"Package compression failed.");bool use=compressed<n;Value<std::uint32_t>(stream,n);Value<std::uint32_t>(stream,use?std::uint32_t(compressed):n);Value<std::uint32_t>(stream,use?1u:0u);Bytes(static_cast<std::ostream&>(stream),use?packed.data():raw.data(),use?compressed:n);remaining-=n;}
   Require(source.peek()==std::char_traits<char>::eof(),"A file changed during export. Save and retry.");auto end=stream.tellp();auto digest=hash.Finish();stream.seekp(hashPosition);Bytes(static_cast<std::ostream&>(stream),digest.data(),digest.size());stream.seekp(end);
  }
  auto length=std::uint64_t(stream.tellp())-start;stream.flush();auto digest=HashRange(stream,start,length);stream.clear();stream.seekp(std::streamoff(start+length));Bytes(static_cast<std::ostream&>(stream),FooterMagic,8);Value<std::uint64_t>(stream,start);Value<std::uint64_t>(stream,length);Bytes(static_cast<std::ostream&>(stream),digest.data(),digest.size());stream.flush();Require(bool(stream),"Package flush failed.");stream.close();Tick(progress,files.size(),files.size(),"Finished");Require(MoveFileExW(staging.c_str(),output.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH),"Cannot publish game (close the running game and retry).");
 }catch(...){DeleteFileW(staging.c_str());throw;}
}
Index Read(const std::filesystem::path& package){
 Index index;index.file=package;std::ifstream stream(package,std::ios::binary);Require(bool(stream),"Cannot open game package.");stream.seekg(0,std::ios::end);auto size=Position(stream);Require(size>=FooterSize,"Game package footer missing.");stream.seekg(std::streamoff(size-FooterSize));char magic[8];Bytes(stream,magic,8);Require(std::equal(magic,magic+8,FooterMagic),"Not an Engine999 game package.");index.start=Value<std::uint64_t>(stream);index.length=Value<std::uint64_t>(stream);Bytes(stream,index.hash.data(),index.hash.size());Require(index.start>=2&&index.start<=size-FooterSize&&index.length==size-FooterSize-index.start,"Invalid package bounds.");Require(HashRange(stream,index.start,index.length)==index.hash,"Game package is damaged. Export or download it again.");stream.seekg(std::streamoff(index.start));Bytes(stream,magic,8);Require(std::equal(magic,magic+8,ArchiveMagic),"Invalid archive header.");auto count=Value<std::uint32_t>(stream);Require(count&&count<=MaxFiles,"Invalid archive count.");std::set<std::wstring> names;auto limit=index.start+index.length;
 for(std::uint32_t i=0;i<count;++i){Entry entry;auto length=Value<std::uint32_t>(stream);Require(length&&length<=32768,"Invalid archive path length.");entry.name.resize(length);Bytes(stream,entry.name.data(),length);Require(SafeName(entry.name)&&names.insert(Key(entry.name)).second,"Unsafe/duplicate archive path.");entry.size=Value<std::uint64_t>(stream);Require(entry.size<=256ull*1024*1024*1024,"Archive file is too large.");Bytes(stream,entry.hash.data(),entry.hash.size());entry.offset=Position(stream);auto remaining=entry.size;
  while(remaining){auto raw=Value<std::uint32_t>(stream),packed=Value<std::uint32_t>(stream),mode=Value<std::uint32_t>(stream);Require(raw&&raw<=Chunk&&raw<=remaining&&packed&&packed<=Chunk+65536&&mode<=1&&(mode||packed==raw),"Invalid archive chunk.");auto p=Position(stream);Require(p<=limit&&packed<=limit-p,"Archive chunk outside package.");stream.seekg(std::streamoff(p+packed));remaining-=raw;}
  Require(Position(stream)<=limit,"Archive outside package.");index.entries.push_back(std::move(entry));
 }
 Require(Position(stream)==limit,"Unexpected archive data.");return index;
}
// Extended-length (\\?\) form: deep Ruby library paths exceed MAX_PATH below long install / cache folders.
static std::filesystem::path Extended(const std::filesystem::path& p){auto text=std::filesystem::absolute(p).lexically_normal().make_preferred().wstring();return text.rfind(L"\\\\?\\",0)==0?std::filesystem::path(text):std::filesystem::path(L"\\\\?\\"+text);}
void Extract(const Index& index,const std::filesystem::path& target,const Progress& progress){
 const auto directory=Extended(target);Directory(directory);Codec codec(false);std::ifstream stream(index.file,std::ios::binary);Require(bool(stream),"Cannot reopen game package.");std::vector<char> raw(Chunk),packed(Chunk+65536);
 for(std::size_t i=0;i<index.entries.size();++i){auto& entry=index.entries[i];Require(SafeName(entry.name),"Unsafe archive path.");Tick(progress,i,index.entries.size(),entry.name);auto destination=directory/std::filesystem::path(Wide(entry.name)).make_preferred();Directory(destination.parent_path());if(Matches(destination,entry))continue;const std::wstring temporary=destination.wstring()+L".e99part";
  try {std::ofstream output(temporary,std::ios::binary|std::ios::trunc);Require(bool(output),"Cannot extract game file.");stream.clear();stream.seekg(std::streamoff(entry.offset));Hash hash;auto remaining=entry.size;
   while(remaining){Tick(progress,i,index.entries.size(),entry.name);auto n=Value<std::uint32_t>(stream),p=Value<std::uint32_t>(stream),mode=Value<std::uint32_t>(stream);Require(n&&n<=Chunk&&n<=remaining&&p&&p<=packed.size()&&mode<=1&&(mode||p==n),"Invalid extraction chunk.");Bytes(stream,packed.data(),p);if(mode){SIZE_T result=0;Require(Decompress(codec.decompressor,packed.data(),p,raw.data(),n,&result)&&result==n,"Game decompression failed.");}else std::copy_n(packed.data(),n,raw.data());hash.Add(raw.data(),n);Bytes(output,raw.data(),n);remaining-=n;}
   Require(hash.Finish()==entry.hash,"Extracted game file checksum failed.");output.close();Require(bool(output),"Extracted file write failed.");/* Antivirus scanners briefly lock freshly written executables: retry sharing / access errors for ~5 s. */bool moved=false;for(int attempt=0;attempt<50&&!moved;++attempt){moved=MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;if(!moved){const DWORD error=GetLastError();if(error!=ERROR_ACCESS_DENIED&&error!=ERROR_SHARING_VIOLATION&&error!=ERROR_LOCK_VIOLATION)break;Sleep(100);}}if(!moved)throw std::runtime_error("Cannot write "+entry.name+" (Windows error "+std::to_string(GetLastError())+"). Close other copies of the game and retry.");
  }catch(...){DeleteFileW(temporary.c_str());throw;}
 }
 Tick(progress,index.entries.size(),index.entries.size(),"Ready");
}
}

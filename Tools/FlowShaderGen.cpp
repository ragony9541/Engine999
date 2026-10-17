// NVIDIA Flow shader generator for the D3D12 backend. Upstream Flow compiles its compute shaders with
// Slang (SPIR-V for Vulkan); this replaces that step with the Windows SDK DXC so no extra toolchain
// is needed. For each computeShader() in a Flow .nfproj it:
//  1. preprocesses the HLSL with DXC,
//  2. finds file-scope resource declarations in declaration order and gives each an explicit
//     register (b/t/s/u counted per class, as Flow's own binding allocator does),
//  3. compiles cs_6_0 DXIL and writes <name>_d3d12.hlsl.h (bytecode) and <name>.hlsl.h (the
//     <name>_Pipeline / <name>_PassParams helpers Flow's C++ includes) in the upstream layout.
// Usage: FlowShaderGen <dxcompiler.dll> <flow root> <project.nfproj> <output dir>
#include <windows.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;
namespace fs = std::filesystem;

namespace {
struct ResourceKind {const char* type;const char* descriptor;char reg;bool texture;bool sampler;};
const ResourceKind kinds[] = {
 {"ConstantBuffer","constantBuffer",'b',false,false},{"StructuredBuffer","structuredBuffer",'t',false,false},
 {"RWStructuredBuffer","rwStructuredBuffer",'u',false,false},{"Buffer","buffer",'t',false,false},
 {"RWBuffer","rwBuffer",'u',false,false},{"Texture1D","texture",'t',true,false},{"Texture2D","texture",'t',true,false},
 {"Texture3D","texture",'t',true,false},{"RWTexture1D","rwTexture",'u',true,false},{"RWTexture2D","rwTexture",'u',true,false},
 {"RWTexture3D","rwTexture",'u',true,false},{"SamplerState","sampler",'s',false,true}};
const char* unsupported[] = {"ByteAddressBuffer","RWByteAddressBuffer","Texture2DArray","Texture1DArray","TextureCube","TextureCubeArray","RWTexture2DArray","RWTexture1DArray","SamplerComparisonState","cbuffer","tbuffer","AppendStructuredBuffer","ConsumeStructuredBuffer"};
const char* qualifiers[] = {"globallycoherent","uniform"};
const char* nonBindings[] = {"static","groupshared","const","struct","typedef","namespace","template","enum","inline"};

struct Resource {std::string name;const ResourceKind* kind;unsigned registerIndex;};
struct Insert {size_t at;std::string text;};

std::string ReadFile(const fs::path& path){std::ifstream in(path,std::ios::binary);if(!in)throw std::runtime_error("cannot read "+path.string());std::stringstream s;s<<in.rdbuf();return s.str();}
void WriteIfChanged(const fs::path& path,const std::string& text){
 std::error_code ec;if(fs::exists(path,ec)){std::ifstream in(path,std::ios::binary);std::stringstream s;s<<in.rdbuf();if(s.str()==text)return;}
 fs::create_directories(path.parent_path());std::ofstream out(path,std::ios::binary);out<<text;if(!out)throw std::runtime_error("cannot write "+path.string());}
bool IsIdent(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_';}
template<size_t N> bool In(const std::string& s,const char* const (&list)[N]){for(auto* x:list)if(s==x)return true;return false;}

struct Token {std::string text;size_t offset;};
// Tokenises preprocessed HLSL (comments already removed), skipping preprocessor lines.
std::vector<Token> Tokenise(const std::string& src){
 std::vector<Token> out;size_t i=0;bool lineStart=true;
 while(i<src.size()){
  const char c=src[i];
  if(c=='\n'){lineStart=true;++i;continue;}
  if(std::isspace(static_cast<unsigned char>(c))){++i;continue;}
  if(lineStart&&c=='#'){while(i<src.size()&&src[i]!='\n')++i;continue;}
  lineStart=false;
  if(c=='"'){size_t j=i+1;while(j<src.size()&&src[j]!='"'){if(src[j]=='\\')++j;++j;}out.push_back({src.substr(i,j+1-i),i});i=j+1;continue;}
  if(IsIdent(c)){size_t j=i;while(j<src.size()&&(IsIdent(src[j])||src[j]=='.'))++j;out.push_back({src.substr(i,j-i),i});i=j;continue;}
  out.push_back({std::string(1,c),i});++i;
 }
 return out;
}

// Finds file-scope resources and the text to insert so each gets an explicit register.
std::vector<Resource> Bind(const std::string& src,std::vector<Insert>& inserts,const std::string& shader){
 const auto tokens=Tokenise(src);std::vector<Resource> resources;std::map<char,unsigned> counts;
 int depth=0;std::vector<size_t> statement;
 for(size_t t=0;t<tokens.size();++t){
  const std::string& s=tokens[t].text;
  if(s=="{"){if(depth==0)statement.clear();++depth;continue;}
  if(s=="}"){--depth;continue;}
  if(depth>0)continue;
  if(s!=";"){statement.push_back(t);continue;}
  // statement complete at file scope
  size_t k=0;while(k<statement.size()&&In(tokens[statement[k]].text,qualifiers))++k;
  if(k<statement.size()){
   const std::string& first=tokens[statement[k]].text;
   if(In(first,unsupported))throw std::runtime_error(shader+": unsupported resource type "+first);
   const ResourceKind* kind=nullptr;for(auto& candidate:kinds)if(first==candidate.type)kind=&candidate;
   if(kind){
    size_t n=k+1;
    if(n<statement.size()&&tokens[statement[n]].text=="<"){int nest=0;for(;n<statement.size();++n){if(tokens[statement[n]].text=="<")++nest;else if(tokens[statement[n]].text==">"&&--nest==0){++n;break;}}}
    if(n>=statement.size()||!IsIdent(tokens[statement[n]].text[0]))throw std::runtime_error(shader+": cannot parse declaration of "+first);
    Resource r{tokens[statement[n]].text,kind,counts[kind->reg]++};
    for(size_t m=n+1;m<statement.size();++m){const auto& x=tokens[statement[m]].text;if(x=="["||x==":")throw std::runtime_error(shader+": arrays and explicit registers are not supported ("+r.name+")");}
    inserts.push_back({tokens[t].offset," : register("+std::string(1,kind->reg)+std::to_string(r.registerIndex)+")"});
    resources.push_back(r);
   }else if(!In(first,nonBindings)&&statement.size()>=2&&tokens[statement.back()].text!=")"){
    // A plain global would land in an implicit $Globals buffer the backend does not bind.
    bool function=false;for(size_t m:statement)if(tokens[m].text=="(")function=true;
    if(!function)throw std::runtime_error(shader+": unsupported file-scope variable near '"+first+"'");
   }
  }
  statement.clear();
 }
 return resources;
}

std::string Apply(const std::string& src,std::vector<Insert> inserts){
 std::string out;out.reserve(src.size()+inserts.size()*24);size_t last=0;
 for(const auto& i:inserts){out.append(src,last,i.at-last);out+=i.text;last=i.at;}
 out.append(src,last,std::string::npos);return out;
}

std::string Blob(IDxcBlob* blob){return blob?std::string(static_cast<const char*>(blob->GetBufferPointer()),blob->GetBufferSize()):std::string();}

struct Dxc {
 ComPtr<IDxcUtils> utils;ComPtr<IDxcCompiler3> compiler;ComPtr<IDxcIncludeHandler> includes;
 explicit Dxc(const fs::path& dll){
  SetDllDirectoryW(dll.parent_path().c_str()); // dxcompiler loads dxil.dll (signing) from the same folder
  HMODULE module=LoadLibraryW(dll.c_str());if(!module)throw std::runtime_error("cannot load "+dll.string());
  auto create=reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module,"DxcCreateInstance"));if(!create)throw std::runtime_error("DxcCreateInstance missing");
  if(FAILED(create(CLSID_DxcUtils,IID_PPV_ARGS(&utils)))||FAILED(create(CLSID_DxcCompiler,IID_PPV_ARGS(&compiler)))||FAILED(utils->CreateDefaultIncludeHandler(&includes)))throw std::runtime_error("DXC initialisation failed");
 }
 std::string Run(const std::string& source,const std::vector<std::wstring>& args,DXC_OUT_KIND kind,const std::string& shader){
  DxcBuffer buffer{source.data(),source.size(),DXC_CP_UTF8};std::vector<LPCWSTR> argv;for(auto& a:args)argv.push_back(a.c_str());
  ComPtr<IDxcResult> result;if(FAILED(compiler->Compile(&buffer,argv.data(),UINT32(argv.size()),includes.Get(),IID_PPV_ARGS(&result))))throw std::runtime_error(shader+": DXC invocation failed");
  HRESULT status=S_OK;result->GetStatus(&status);
  ComPtr<IDxcBlobUtf8> errors;result->GetOutput(DXC_OUT_ERRORS,IID_PPV_ARGS(&errors),nullptr);
  if(FAILED(status))throw std::runtime_error(shader+":\n"+(errors?std::string(errors->GetStringPointer(),errors->GetStringLength()):std::string("compile failed")));
  ComPtr<IDxcBlob> output;result->GetOutput(kind,IID_PPV_ARGS(&output),nullptr);return Blob(output.Get());
 }
};

std::wstring Wide(const std::string& s){return fs::path(s).wstring();}

std::string BytecodeHeader(const std::string& variable,const std::string& dxil){
 std::ostringstream o;o<<"// Generated by Tools/FlowShaderGen (DXC, cs_6_0). Do not edit.\n#pragma once\nconst unsigned char "<<variable<<"[] = {";
 for(size_t i=0;i<dxil.size();++i){if(i%16==0)o<<"\n  ";char b[8];std::snprintf(b,sizeof(b),"0x%02x,",static_cast<unsigned char>(dxil[i]));o<<b;}
 o<<"\n};\n";return o.str();
}

std::string PipelineHeader(const std::string& name,const std::vector<Resource>& resources){
 const std::string variant=name+"_d3d12";const std::string bytecode=variant+"_hlsl";const size_t count=resources.empty()?1:resources.size();
 std::ostringstream o;
 o<<"// Generated by Tools/FlowShaderGen for the Engine999 D3D12 Flow backend. Do not edit.\n#pragma once\n#include \""<<variant<<".hlsl.h\"\n";
 o<<"\nstruct "<<name<<"_Pipeline\n{\n\tNvFlowContextInterface* contextInterface;\n\tNvFlowComputePipeline* pipeline;\n};\n";
 o<<"\ninline void "<<name<<"_init(NvFlowContextInterface* contextInterface, NvFlowContext* context, "<<name<<"_Pipeline* ptr)\n{\n"
    "\tptr->contextInterface = contextInterface;\n\tNvFlowBindingDesc bindingDescs["<<count<<"] = {};\n\tNvFlowComputePipelineDesc desc = {};\n";
 for(size_t i=0;i<resources.size();++i){const auto& r=resources[i];
  o<<"\tbindingDescs["<<i<<"].type = eNvFlowDescriptorType_"<<r.kind->descriptor<<";\n"
     "\tbindingDescs["<<i<<"].bindingDesc.d3d12.registerHlsl = eNvFlowRegisterHlsl_"<<r.kind->reg<<";\n"
     "\tbindingDescs["<<i<<"].bindingDesc.d3d12.registerBegin = "<<r.registerIndex<<";\n"
     "\tbindingDescs["<<i<<"].bindingDesc.d3d12.numRegisters = 1;\n\tbindingDescs["<<i<<"].bindingDesc.d3d12.space = 0;\n";}
 o<<"\tdesc.numBindingDescs = "<<resources.size()<<";\n\tdesc.bindingDescs = bindingDescs;\n\tdesc.bytecode.data = "<<bytecode<<";\n\tdesc.bytecode.sizeInBytes = sizeof("<<bytecode<<");\n"
    "\tptr->pipeline = ptr->contextInterface->createComputePipeline(context, &desc);\n}\n";
 o<<"\ninline void "<<name<<"_destroy(NvFlowContext* context, "<<name<<"_Pipeline* ptr)\n{\n\tptr->contextInterface->destroyComputePipeline(context, ptr->pipeline);\n}\n";
 o<<"\nstruct "<<name<<"_PassParams\n{\n";
 for(const auto& r:resources)o<<"\t"<<(r.kind->sampler?"NvFlowSampler":r.kind->texture?"NvFlowTextureTransient":"NvFlowBufferTransient")<<"* "<<r.name<<";\n";
 if(resources.empty())o<<"\tint unused;\n";
 o<<"};\n";
 o<<"\ninline void "<<name<<"_addPassCompute(NvFlowContext* context, "<<name<<"_Pipeline* ptr, NvFlowUint3 gridDim, const "<<name<<"_PassParams* params)\n{\n"
    "\tNvFlowDescriptorWrite descriptorWrites["<<count<<"] = {};\n\tNvFlowResource resources["<<count<<"] = {};\n\tNvFlowPassComputeParams passComputeParams = {};\n"
    "\tpassComputeParams.pipeline = ptr->pipeline;\n\tpassComputeParams.gridDim = gridDim;\n";
 for(size_t i=0;i<resources.size();++i){const auto& r=resources[i];
  o<<"\tdescriptorWrites["<<i<<"].type = eNvFlowDescriptorType_"<<r.kind->descriptor<<";\n"
     "\tdescriptorWrites["<<i<<"].write.d3d12.registerHlsl = eNvFlowRegisterHlsl_"<<r.kind->reg<<";\n"
     "\tdescriptorWrites["<<i<<"].write.d3d12.registerIndex = "<<r.registerIndex<<";\n\tdescriptorWrites["<<i<<"].write.d3d12.space = 0;\n"
     "\tresources["<<i<<"]."<<(r.kind->sampler?"sampler":r.kind->texture?"textureTransient":"bufferTransient")<<" = params->"<<r.name<<";\n";}
 o<<"\tpassComputeParams.numDescriptorWrites = "<<resources.size()<<";\n\tpassComputeParams.descriptorWrites = descriptorWrites;\n\tpassComputeParams.resources = resources;\n"
    "\tpassComputeParams.debugLabel = \""<<name<<"\";\n\tptr->contextInterface->addPassCompute(context, &passComputeParams);\n}\n";
 return o.str();
}

// nfproj lines look like includeDir("../../../include/nvflow"); computeShader("shaders/X.hlsl");
std::vector<std::string> Calls(const std::string& project,const std::string& function){
 std::vector<std::string> out;size_t at=0;const std::string key=function+"(\"";
 while((at=project.find(key,at))!=std::string::npos){at+=key.size();const size_t end=project.find('"',at);out.push_back(project.substr(at,end-at));at=end;}
 return out;
}
}

int main(int argc,char** argv){
 try{
  if(argc!=5){std::fprintf(stderr,"usage: FlowShaderGen <dxcompiler.dll> <flow root> <project.nfproj> <output dir>\n");return 2;}
  const fs::path dll=argv[1],root=argv[2],projectPath=argv[3],output=argv[4];
  const std::string project=ReadFile(projectPath);
  std::vector<std::wstring> includeArgs;
  for(std::string dir:Calls(project,"includeDir")){while(dir.rfind("../",0)==0)dir.erase(0,3);includeArgs.push_back(L"-I");includeArgs.push_back((root/dir).wstring());}
  Dxc dxc(dll);unsigned built=0;
  for(const auto& shaderPath:Calls(project,"computeShader")){
   const fs::path source=projectPath.parent_path()/shaderPath;const std::string name=source.stem().string();
   std::vector<std::wstring> preprocess={source.wstring(),L"-P",L"-HV",L"2018"};preprocess.insert(preprocess.end(),includeArgs.begin(),includeArgs.end());
   const std::string text=dxc.Run(ReadFile(source),preprocess,DXC_OUT_HLSL,name);
   std::vector<Insert> inserts;const auto resources=Bind(text,inserts,name);
   const std::string bound=Apply(text,inserts);
   const std::vector<std::wstring> compile={Wide(name+".hlsl"),L"-E",L"main",L"-T",L"cs_6_0",L"-HV",L"2018",L"-O3",L"-Qstrip_debug",L"-Qstrip_reflect"};
   const std::string dxil=dxc.Run(bound,compile,DXC_OUT_OBJECT,name);
   const fs::path dir=output/fs::path(shaderPath).parent_path();
   WriteIfChanged(dir/(name+"_d3d12.hlsl.h"),BytecodeHeader(name+"_d3d12_hlsl",dxil));
   WriteIfChanged(dir/(name+".hlsl.h"),PipelineHeader(name,resources));
   ++built;
  }
  std::printf("FlowShaderGen: %u shaders from %s\n",built,projectPath.filename().string().c_str());
  return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FlowShaderGen error: %s\n",e.what());return 1;}
}

#include "EyeModel.h"
#include <iostream>
#include <stdexcept>
int wmain(int argc,wchar_t** argv){try{
 if(argc<2||argc>4)throw std::runtime_error("Usage: EyeConverter output.E999 [radius_meters] [pupil_radius_meters]");
 std::filesystem::path path=argv[1];if(path.extension()!=L".E999"&&path.extension()!=L".e999")throw std::runtime_error("Output must use .E999 extension.");
 auto number=[](const wchar_t* value){std::wstring text=value;size_t used=0;float result=std::stof(text,&used);if(used!=text.size())throw std::runtime_error("Eye parameters must be complete numbers.");return result;};
 e999::EyeModelSettings settings;if(argc>=3){settings.radius=number(argv[2]);settings.pupilRadius=.002f*settings.radius/.012f;}if(argc==4)settings.pupilRadius=number(argv[3]);
 auto texture=path.parent_path()/(path.stem().wstring()+L"_iris.png");if(std::filesystem::exists(path)||std::filesystem::exists(texture))throw std::runtime_error("Choose an unused model name; existing models and textures are preserved.");
 auto model=e999::BuildAnatomicalEye(settings);model.materials[4].albedoTexture=texture.filename().generic_u8string();auto image=e999::BuildIrisTexture(settings);
 std::filesystem::create_directories(std::filesystem::absolute(path).parent_path());e999::SavePng(texture,image);try{e999::E999File::Save(path,model);}catch(...){std::error_code ignored;std::filesystem::remove(texture,ignored);throw;}
 std::cout<<"Anatomical eye saved: closed cornea/aqueous/lens, open pupil, iris, sclera and retinal backing. Use RT advanced_glass=true and bounces=8.\n";return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}

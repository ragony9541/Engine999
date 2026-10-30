// Mouse buttons reach script input through real window messages (input.pressed?(:mouse_left),
// ui.clicked?). The left button was once never recorded, which no test noticed because UI tests
// pushed their clicks straight into the engine controls.
#include "Engine/core/Input.h"
#include "Engine/core/Window.h"
#include <iostream>
#include <stdexcept>
#include <string>
using namespace e999;
static void Need(bool ok,const std::string& message){if(!ok)throw std::runtime_error(message);}
int main(){try{
    Window window(64,64,L"WindowInputTests");const HWND handle=window.GetNativeHandle();
    struct Button{int key;UINT down,up;const char* name;};
    for(const Button& button:{Button{VK_LBUTTON,WM_LBUTTONDOWN,WM_LBUTTONUP,"left"},Button{VK_RBUTTON,WM_RBUTTONDOWN,WM_RBUTTONUP,"right"},Button{VK_MBUTTON,WM_MBUTTONDOWN,WM_MBUTTONUP,"middle"}}){
        Input::Reset();
        SendMessageW(handle,button.down,0,MAKELPARAM(10,10));
        Need(Input::IsKeyDown(button.key)&&Input::IsKeyPressed(button.key),std::string(button.name)+" press not recorded");
        SendMessageW(handle,button.up,0,MAKELPARAM(10,10));
        Need(!Input::IsKeyDown(button.key)&&GetCapture()!=handle,std::string(button.name)+" release not recorded");
        Need(Input::IsKeyPressed(button.key),std::string(button.name)+" click shorter than a frame was lost");
    }
    // A press whose release never arrives must not stay held.
    Input::Reset();SendMessageW(handle,WM_LBUTTONDOWN,0,0);SendMessageW(handle,WM_CAPTURECHANGED,0,0);Need(!Input::IsKeyDown(VK_LBUTTON),"Left button stuck after losing capture");ReleaseCapture();
    std::cout<<"Window mouse input passed.\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}

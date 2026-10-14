#pragma once
#include "Engine/core/EngineControls.h"
#include "Engine/core/Window.h"
namespace e999 {
class GameUi {
public:GameUi(HWND parent,EngineControls&);~GameUi();void Update();unsigned Count()const{return unsigned(m_Windows.size());}
private:struct Item {GameUi* owner;std::string id;HWND window=nullptr;GameUiNode node;};int m_Width=-1,m_Height=-1;HWND m_Parent;EngineControls& m_Control;std::map<std::string,std::unique_ptr<Item>> m_Windows;static LRESULT CALLBACK Proc(HWND,UINT,WPARAM,LPARAM);
};
}

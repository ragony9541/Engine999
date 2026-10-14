#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <QStringList>
#include <QPoint>
#include <functional>
struct IDropTarget;
namespace e999 {
class ViewportDropTarget {
public:
 ViewportDropTarget(HWND,std::function<bool()>,std::function<void(const QStringList&,QPoint)>);
 ~ViewportDropTarget();
 // Borrowed COM receiver for platform integration checks; lifetime belongs to this registration.
 IDropTarget* NativeReceiver()const;
private:struct Impl;Impl* m_Impl=nullptr;HWND m_Window=nullptr;
};
}

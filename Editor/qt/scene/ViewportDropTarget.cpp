#include "ViewportDropTarget.h"
#include <oleidl.h>
#include <shellapi.h>
#include <QFileInfo>
#include <stdexcept>
namespace e999 {
struct ViewportDropTarget::Impl:IDropTarget {
 ULONG refs=1;bool valid=false;HWND window;std::function<bool()> allowed;std::function<void(const QStringList&,QPoint)> dropped;
 FORMATETC Format()const{return {CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};}
 bool Accept(IDataObject* data)const{auto format=Format();return data&&allowed()&&SUCCEEDED(data->QueryGetData(&format));}
 HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid,void** out)override{if(!out)return E_POINTER;*out=nullptr;if(iid==IID_IUnknown||iid==IID_IDropTarget){*out=static_cast<IDropTarget*>(this);AddRef();return S_OK;}return E_NOINTERFACE;}
 ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
 ULONG STDMETHODCALLTYPE Release()override{auto count=--refs;if(!count)delete this;return count;}
 HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* data,DWORD,POINTL,DWORD* effect)override{valid=Accept(data);*effect=valid?(*effect&DROPEFFECT_COPY):DROPEFFECT_NONE;return S_OK;}
 HRESULT STDMETHODCALLTYPE DragOver(DWORD,POINTL,DWORD* effect)override{*effect=valid&&allowed()?(*effect&DROPEFFECT_COPY):DROPEFFECT_NONE;return S_OK;}
 HRESULT STDMETHODCALLTYPE DragLeave()override{valid=false;return S_OK;}
 HRESULT STDMETHODCALLTYPE Drop(IDataObject* data,DWORD,POINTL location,DWORD* effect)override{
  *effect=DROPEFFECT_NONE;if(!Accept(data))return S_OK;auto format=Format();STGMEDIUM storage{};if(FAILED(data->GetData(&format,&storage)))return S_OK;
  QStringList files;auto drop=static_cast<HDROP>(storage.hGlobal);UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);if(count<=64)for(UINT i=0;i<count;++i){UINT size=DragQueryFileW(drop,i,nullptr,0);std::wstring path(size+1,L'\0');DragQueryFileW(drop,i,path.data(),size+1);path.resize(size);files<<QString::fromStdWString(path);}ReleaseStgMedium(&storage);POINT p{location.x,location.y};ScreenToClient(window,&p);try{if(!files.empty()){dropped(files,QPoint(p.x,p.y));*effect=DROPEFFECT_COPY;}}catch(...){return E_FAIL;}return S_OK;
 }
};
ViewportDropTarget::ViewportDropTarget(HWND window,std::function<bool()> allowed,std::function<void(const QStringList&,QPoint)> dropped):m_Window(window){m_Impl=new Impl;m_Impl->window=window;m_Impl->allowed=std::move(allowed);m_Impl->dropped=std::move(dropped);auto result=RegisterDragDrop(window,m_Impl);if(FAILED(result)){m_Impl->Release();m_Impl=nullptr;throw std::runtime_error("Cannot register the embedded viewport drag/drop target.");}}
ViewportDropTarget::~ViewportDropTarget(){if(m_Impl){RevokeDragDrop(m_Window);m_Impl->Release();}}
IDropTarget* ViewportDropTarget::NativeReceiver()const{return m_Impl;}
}

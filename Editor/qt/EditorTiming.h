#pragma once
#include <array>
#include <chrono>
#include <iostream>
namespace e999::editorTiming {
inline bool active=false;
struct Row {unsigned long long count=0;double microseconds=0;};
inline std::array<Row,4> rows{};
struct Scope {int slot;bool enabled;std::chrono::steady_clock::time_point start;Scope(int s):slot(s),enabled(active){if(enabled)start=std::chrono::steady_clock::now();}~Scope(){if(enabled){auto& row=rows[slot];++row.count;row.microseconds+=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();}}};
inline void Print(){const char* names[]={"gizmo_rebuild","gizmo_pixels","inspector_sync","qt_events"};for(size_t i=0;i<rows.size();++i)if(rows[i].count)std::cout<<names[i]<<" count="<<rows[i].count<<" average_us="<<rows[i].microseconds/rows[i].count<<'\n';}
}

#pragma once
#include <DirectXMath.h>
// Weather handed to both renderers each frame (Shaders/common/Weather.hlsli). Application turns the script values
// (graphics.rain / snow / wetness / snow_cover / puddles) into the current surface state: ground gets wet and snow
// settles over time and dries / melts more slowly.
struct WeatherState{
    float wetness=0;   // 0..1 surface water
    float snowCover=0; // 0..1 snow lying on faces turned up
    float rain=0;      // 0..1 falling rain (streaks, puddle ripples)
    float snow=0;      // 0..1 falling snow
    float puddles=.6f; // 0..1 how much flat ground holds standing water
    float time=0;      // seconds, animates falling and ripples
    DirectX::XMFLOAT3 light{0,0,0}; // radiance lighting the streaks and flakes (sky + sun)
    // Storm lightning (graphics.lightning): bolt azimuth (rad), bolt shape seed, bolt brightness 0..1, sky flash 0..1.
    DirectX::XMFLOAT4 lightning{0,0,0,0};
    bool Active()const{return wetness>0||snowCover>0||rain>0||snow>0;}
};

// Map precipitation policy and SDL weather admission before a view exists.
#include "PreRTS.h"
#include "Common/GameMemory.h"
#include "Common/GlobalData.h"
#include "GameClient/Snow.h"
#include "GameLogic/ScriptEngine.h"
#include "W3DDevice/GameClient/W3DSnow.h"
#include "W3DDevice/GameClient/W3DTerrainVisual.h"
#include "W3DDevice/GameClient/W3DShaderManager.h"
#include "Platform/RenderPost.h"
#include "PosixDevice9.h"
#include "SdlGpuFrame.h"
#include "dx8wrapper.h"
#include "Platform/RendererName.h"
#include "ww3d.h"
#include "wwmath.h"
#include <SDL3/SDL.h>
#include <cmath>
#include <cstdio>
#include <cstring>
const Char *g_strFile="data\\Generals.str";
const Char *g_csfFile="data\\%s\\Generals.csf";
static char prefix[]="";char *gAppPrefix=prefix;
RenderWindow ApplicationHWnd=NULL;Bool ApplicationIsBorderless=FALSE;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::printf("FAIL %u: %s\n",__LINE__,#x);}}while(0)
static void cpu() {
    const auto rain=weatherForMap("exRAINDROP.tga",TRUE,100,100);
    CHECK(rain.kind==WEATHER_KIND_RAIN && !rain.useRainSpells);
    CHECK(weatherForMap("ExSnowFlake1.tga",FALSE,100,100).kind==WEATHER_KIND_SNOW);
    CHECK(weatherForMap("ExSnowFlake.tga",FALSE,0,100).kind==WEATHER_KIND_SNOW);
    CHECK(weatherForMap("ExSnowFlake1n.tga",FALSE,0,100).kind==WEATHER_KIND_SNOW);
    CHECK(weatherForMap("EXGreenRainDrop.tga",TRUE,100,100).kind==WEATHER_KIND_NONE);
    CHECK(weatherForMap("EXWaterfall.dds",FALSE,0,100).kind==WEATHER_KIND_NONE);
    CHECK(weatherForMap(nullptr,TRUE,100,100).kind==WEATHER_KIND_SNOW);
    CHECK(weatherForMap(nullptr,FALSE,41,100).kind==WEATHER_KIND_SAND);
    const auto temperate=weatherForMap(nullptr,FALSE,40,100);
    CHECK(temperate.kind==WEATHER_KIND_RAIN && temperate.useRainSpells);
    CHECK(weatherForMap(nullptr,FALSE,0,0).kind==WEATHER_KIND_RAIN);
    CHECK(std::fabs(weatherWrap(1124,0,1024)-100)<.001f);
    CHECK(std::fabs(weatherWrap(-100,0,1024)-924)<.001f);
    CHECK(std::fabs(weatherWrap(700,300,1024)-weatherWrap(700,500,1024))<.001f);
    CHECK(NativePostEnvironmentPolicy::chooseHaze(true,false,true,true,true,true)==NativePostEnvironmentPolicy::Weather);
    CHECK(NativePostEnvironmentPolicy::chooseHaze(true,false,true,true,true,false)==NativePostEnvironmentPolicy::WarmLight);
}
class WindTerrain : public W3DTerrainVisual {
public:
    void selectLightBreeze() { m_treeWind.resolve(1,{1}); }
};
class WeatherFixture : public W3DSnowManager {
public:
    WeatherFixture(){m_startingHeights=nullptr;m_fullTimePeriod=1;}
    // A custom emitter keeps the original renderer and the Weather option's base wind.
    void sampleCustomMapWind(){setWeatherPresentation(1.0f,1.0f,0.0f);}
    void sampleWind(WeatherKind kind,float gust,float envelope=1.f) {
        m_weatherKind=kind;
        setWeatherPresentation(gust,.9f*envelope,1.f/30.f,envelope);
    }
    void sampleSnow(float gust,float envelope) {
        sampleWind(WEATHER_KIND_SNOW,gust,envelope);
    }
};
static int gpu() {
    if(!SDL_Init(SDL_INIT_VIDEO))return 77;
    SDL_SetHint("ZH_OFFSCREEN_FRAMES","1");SDL_SetHint("ZH_OFFSCREEN_HZ","0");
    initMemoryManager();WWMath::Init();bool initialized=DX8Wrapper::Init(NULL);
    if(!initialized || WW3D::Set_Render_Device(0,16,16,32,1,false,false,false)!=WW3D_ERROR_OK) {
        if(initialized)DX8Wrapper::Shutdown();WWMath::Shutdown();SDL_Quit();return 77;
    }
    auto *device=static_cast<PosixDevice9 *>(DX8Wrapper::_Get_D3D_Device());
    if(!device || !device->Get_Gpu() || !device->Get_Gpu()->Supports_Scene_Depth()) {
        DX8Wrapper::Shutdown();WWMath::Shutdown();SDL_Quit();return 77;
    }
    CHECK(Renderer_Has_Gpu());
    CHECK(DX8Wrapper::Supports_Renderer_Feature(RendererFeature::Weather));
    CHECK(RenderPost::EnvironmentAvailable());
    {
        GlobalData data;auto *savedData=TheWritableGlobalData;TheWritableGlobalData=&data;
        ScriptEngine script;auto *savedScript=TheScriptEngine;TheScriptEngine=&script;
        const auto *savedSettings=TheWeatherSetting.getNonOverloadedPointer();
        auto *mapSettings=newInstance(WeatherSetting);TheWeatherSetting=mapSettings;
        auto &breeze=const_cast<BreezeInfo &>(script.getBreezeInfo());breeze={};
        breeze.m_directionVec.x=1;breeze.m_breezePeriod=LOGICFRAMES_PER_GAME_SECOND*5;
        WeatherFixture weather;auto *savedSnow=TheSnowManager;TheSnowManager=&weather;
        data.m_weatherEffects=TRUE;data.m_classicGraphics=FALSE;
        RenderPost::Settings settings;settings.Chain="off";device->Begin_Post(settings);
        CHECK(!device->Post_Active()); // native weather needs neither post chain nor current view
        weather.update();CHECK(weather.isWeatherOn());CHECK(weather.getWeatherKind()==WEATHER_KIND_NONE);
        // Capability is stable before a map exists; it must not invent a map's
        // gust, smoke drift or tree sway during loading or after map teardown.
        CHECK(weather.getWeatherWind().x==0 && weather.getWeatherWind().y==0 && weather.getWeatherWind().z==0);
        CHECK(weather.getWeatherGust()==0 && weather.getWeatherIntensity()==0);
        CHECK(&weatherBreezeInfo()==&script.getBreezeInfo());
        weather.sampleCustomMapWind();
        CHECK(weather.getWeatherWind().x==.0625f && weather.getWeatherWind().y==0 && weather.getWeatherWind().z==0);
        CHECK(weatherBreezeInfo().m_intensity==.055f);
        CHECK(weatherBreezeInfo().m_lean==.08f);
        CHECK(weatherBreezeInfo().m_breezePeriod==LOGICFRAMES_PER_GAME_SECOND*3);
        CHECK(weatherBreezeInfo().m_directionVec.x==1 && weatherBreezeInfo().m_directionVec.y==0);
        CHECK(weatherVegetationWind().rate==1.f && weatherVegetationWind().storm==0.f);
        breeze.m_intensity=breeze.m_lean=.055f;
        weather.sampleSnow(.75f,1.f);
        const BreezeInfo low=weatherBreezeInfo();
        CHECK(low.m_intensity>breeze.m_intensity && low.m_lean>breeze.m_lean);
        CHECK(weatherVegetationWind().rate==.75f);
        weather.sampleSnow(1.25f,1.f);
        CHECK(weatherVegetationWind().rate==1.25f && weatherVegetationWind().storm==1.f);
        CHECK(weatherBreezeInfo().m_intensity>low.m_intensity && weatherBreezeInfo().m_lean>low.m_lean);
        CHECK(weatherBreezeInfo().m_breezeVersion==low.m_breezeVersion);
        CHECK(breeze.m_intensity==.055f && breeze.m_lean==.055f);
        // The map can change heading independently of the gust phase.
        ++breeze.m_breezeVersion;
        breeze.m_directionVec.x=0; breeze.m_directionVec.y=-1;
        weather.sampleSnow(1.25f,.5f);
        CHECK(weatherBreezeInfo().m_breezeVersion!=low.m_breezeVersion);
        CHECK(weatherBreezeInfo().m_directionVec.y==-1 && weatherBreezeInfo().m_directionVec.x==0);
        CHECK(weather.getWeatherWind().x==0 && weather.getWeatherWind().y<0);
        CHECK(weatherVegetationWind().rate==1.125f && weatherVegetationWind().storm==.5f);
        weather.sampleSnow(1.25f,0.f);
        CHECK(weatherVegetationWind().rate==1.f && weatherVegetationWind().storm==0.f);
        CHECK(weatherBreezeInfo().m_intensity==breeze.m_intensity && weatherBreezeInfo().m_lean==breeze.m_lean);
        CHECK(weatherBreezeInfo().m_breezePeriod==breeze.m_breezePeriod);
        // Full and light profiles must agree on the gust shape and heading.
        // The quarter scale applies once to each horizontal wind input.
        {
            WindTerrain terrain;
            auto *original=TheTerrainVisual;TheTerrainVisual=&terrain;
            weather.sampleWind(WEATHER_KIND_SAND,1.2f);
            const auto full=weatherBreezeInfo();
            const float drift=weather.getWeatherWind().y;
            weather.sampleWind(WEATHER_KIND_SAND,.06f);
            CHECK(weatherBreezeInfo().m_intensity<.2f*breeze.m_intensity);
            CHECK(weatherBreezeInfo().m_lean<.25f*breeze.m_lean);
            CHECK(weatherBreezeInfo().m_breezeVersion==full.m_breezeVersion);
            terrain.selectLightBreeze();
            weather.sampleWind(WEATHER_KIND_SAND,1.2f);
            CHECK(weather.getWeatherGust()==.3f && std::fabs(weatherVegetationWind().rate-.3f)<1.e-6f);
            CHECK(weather.getWeatherWind().y==drift*.25f);
            CHECK(weatherBreezeInfo().m_intensity==full.m_intensity*.25f);
            CHECK(weatherBreezeInfo().m_lean==full.m_lean*.25f);
            CHECK(weatherBreezeInfo().m_directionVec.y==-1 && weatherBreezeInfo().m_breezePeriod==full.m_breezePeriod);
            weather.sampleWind(WEATHER_KIND_RAIN,1.2f);
            CHECK(weather.getWeatherIntensity()==.9f && weather.getWeatherGust()==.3f);
            weather.sampleWind(WEATHER_KIND_RAIN,1.2f,0.f);
            CHECK(weatherBreezeInfo().m_intensity==.3f*breeze.m_intensity);
            weather.sampleWind(WEATHER_KIND_RAIN,.8f,0.f);
            CHECK(weatherBreezeInfo().m_intensity==.2f*breeze.m_intensity);
            weather.sampleWind(WEATHER_KIND_RAIN,.08f,0.f);
            CHECK(weather.getWeatherIntensity()==0.f && weather.getWeatherWind().y==0.f);
            CHECK(weatherBreezeInfo().m_breezePeriod==breeze.m_breezePeriod);
            CHECK(weatherBreezeInfo().m_intensity<.05f*breeze.m_intensity);
            CHECK(breeze.m_intensity==.055f && breeze.m_lean==.055f);
            data.m_weatherEffects=FALSE;weather.update();
            CHECK(weather.getWeatherGust()==0 && weatherBreezeInfo().m_lean==.25f*breeze.m_lean);
            data.m_classicGraphics=TRUE;weather.update();
            CHECK(&weatherBreezeInfo()==&script.getBreezeInfo());
            TheTerrainVisual=original;
            data.m_classicGraphics=FALSE;data.m_weatherEffects=TRUE;weather.update();
        }
        weather.sampleSnow(1.25f,1.f);
        // The fork's script visibility hides its gust presentation too, while
        // the stable device capability remains admitted for later restoration.
        weather.setVisible(FALSE);weather.update();CHECK(!weather.isVisible() && weather.isWeatherOn());
        CHECK(weatherVegetationWind().rate==1.f && weatherVegetationWind().storm==0.f);
        CHECK(weather.getWeatherWind().x==0 && weather.getWeatherWind().y==0 && weather.getWeatherWind().z==0);
        CHECK(&weatherBreezeInfo()==&script.getBreezeInfo());
        data.m_weatherEffects=FALSE;weather.update();CHECK(!weather.isWeatherOn());
        CHECK(&weatherBreezeInfo()==&script.getBreezeInfo());
        data.m_weatherEffects=TRUE;data.m_classicGraphics=TRUE;weather.update();CHECK(!weather.isWeatherOn());
        CHECK(weatherVegetationWind().rate==1.f && weatherVegetationWind().leafOffset==0.f);
        data.m_classicGraphics=FALSE;weather.update();CHECK(weather.isWeatherOn());
        weather.reset();CHECK(!weather.isWeatherOn() && weather.getWeatherKind()==WEATHER_KIND_NONE && weather.isVisible());
        TheSnowManager=savedSnow;TheScriptEngine=savedScript;TheWritableGlobalData=savedData;
        TheWeatherSetting=savedSettings;mapSettings->deleteInstance();
    }
    DX8Wrapper::Shutdown();WWMath::Shutdown();SDL_Quit();return failures?1:0;
}
int main(int argc,char **argv){cpu();int result=argc>1 && !std::strcmp(argv[1],"--gpu")?gpu():0;std::printf("Baseline native weather: %u checks, %u failures\n",checks,failures);return result?result:failures?1:0;}

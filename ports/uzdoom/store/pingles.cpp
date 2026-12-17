#include <pinstant/pin_engine.h>
#include <pinstant/pin.h>
#include <pinstant/pin_gfx.h>
#include <pinstant/pin_input.h>
#include "c_console.h"
#include "c_bind.h"
#include "c_cvars.h"
#include "m_argv.h"
#include "cmdlib.h"
#include "i_interface.h"
#include "i_video.h"
#include "v_video.h"
#include "st_start.h"
#include <cstring>
#include <signal.h>
extern const char *const BACKEND="Pinstant";
FString sys_ostype="Pinstant";
FArgs *Args;
int GameMain();
void I_StartupJoysticks();
FString I_DetectOS(){return "Pinstant";}
double PerfToSec=1.e-6, PerfToMillisec=.001;
bool PerfAvailable=false;
CVAR(String,queryiwad_key,"shift",CVAR_GLOBALCONFIG | CVAR_ARCHIVE);
void CalculateCPUSpeed(){}
void I_SetIWADInfo(){}
extern "C" int I_FileAvailable(const char*){return 0;}
void I_ShowFatalError(const char *s){pin_log("UZ fatal %.190s",s);pin_exit(1);}
void I_PrintStr(const char *cp){if(cp && *cp && *cp!='\n') pin_log("UZ %.184s",cp);}
void RedrawProgressBar(int,int){}
void CleanProgressBar(){}
bool I_PickIWad(bool,FStartupSelectionInfo&){return true;}
void I_PutInClipboard(const char*){}
FString I_GetFromClipboard(bool){return "";}
FString I_GetCWD(){return "/uz/";}
bool I_ChDir(const char*){return false;}
unsigned int I_MakeRNGSeed(){return (unsigned)pin_time_us();}
void I_OpenShellFolder(const char*){}
FString GetUserFile(const char *f){return FString("/save/uzdoom/")+f;}
FString M_GetAppDataPath(bool){return "/uz/";}
FString M_GetCachePath(bool,FString){return "/save/uzdoom/";}
FString M_GetAutoexecPath(){return "/save/uzdoom/autoexec.cfg";}
FString M_GetConfigPath(bool){return "/save/uzdoom/uzdoom.ini";}
FString M_GetDocumentsPath(){return "/save/uzdoom/";}
FString M_GetScreenshotsPath(){return "/save/uzdoom/";}
FString M_GetSavegamesPath(){return "/save/uzdoom/";}
FString M_GetDemoPath(){return "/save/uzdoom/";}
FString M_GetNormalizedPath(const char* p){return p;}
static constexpr int W=960,H=540;
#include <pgl/pgl_gles.h>
#include "gles/gles_framebuffer.h"
static uint64_t boot;
static int frames;
extern "C" int ramfs_add(const char*,void*,size_t);
extern "C" void uz_music_poll();
extern bool GUICapture;
static bool mount_archive(const char *name){
 size_t n=0;
 void *bytes=pin_engine_data_load(name,&n);
 char path[96];
 snprintf(path,sizeof path,"/uz/%s",name);
 return bytes && n && ramfs_add(path,bytes,n)>=0;
}

SystemBaseFrameBuffer::SystemBaseFrameBuffer(void*,bool):DFrameBuffer(W,H){SetVirtualSize(W,H);}
bool SystemBaseFrameBuffer::IsFullscreen(){return true;}
int SystemBaseFrameBuffer::GetClientWidth(){return W;}
int SystemBaseFrameBuffer::GetClientHeight(){return H;}
void SystemBaseFrameBuffer::ToggleFullscreen(bool){}
void SystemBaseFrameBuffer::SetWindowSize(int,int){}
SystemGLFrameBuffer::SystemGLFrameBuffer(void* h,bool f):SystemBaseFrameBuffer(h,f),GLContext(nullptr){
  if(pgl_es_init(W,H)<0)pin_exit(2);
  pin_log("UZ GLES framebuffer %dx%d",W,H);
}
SystemGLFrameBuffer::~SystemGLFrameBuffer(){pgl_es_shutdown();}
int SystemGLFrameBuffer::GetClientWidth(){return W;}
int SystemGLFrameBuffer::GetClientHeight(){return H;}
void SystemGLFrameBuffer::SetVSync(bool){}
void SystemGLFrameBuffer::SwapBuffers(){
    uz_music_poll();
    if(pin_quit_requested())pin_exit(0);
    if(pgl_es_swap_buffers()<0)pin_exit(3);
    if(++frames==1||frames==150||frames==450)
        pin_log("UZ GLES frame %d elapsed %u ms",frames,(unsigned)((pin_time_us()-boot)/1000));
    if(frames==1){
        Bindings.DoBind("uparrow","+forward"); Bindings.DoBind("downarrow","+back");
        Bindings.DoBind("leftarrow","+left"); Bindings.DoBind("rightarrow","+right");
        Bindings.DoBind("ctrl","+attack"); Bindings.DoBind("space","+use");
        Bindings.DoBind("w","+forward"); Bindings.DoBind("s","+back");
        Bindings.DoBind("a","+moveleft"); Bindings.DoBind("d","+moveright");
        Bindings.DoBind("e","+use");
        Bindings.DoBind("shift","+speed");
        Bindings.DoBind("tab","togglemap");
        Bindings.DoBind("q","weapprev"); Bindings.DoBind("r","weapnext");
        Bindings.DoBind("f2","menu_save"); Bindings.DoBind("f3","menu_load");
        Bindings.DoBind("f6","quicksave"); Bindings.DoBind("f9","quickload");
        Bindings.DoBind("f5","save pinstant QuickSave");
        Bindings.DoBind("f8","load pinstant");
        for(int i=1;i<8;i++){
           char key[2]={(char)('0'+i),0};char cmd[16];snprintf(cmd,sizeof cmd,"slot %d",i);
           Bindings.DoBind(key,cmd);
        }
    }
}
class PinVideo:public IVideo{
  DFrameBuffer* CreateFrameBuffer() override{return new OpenGLESRenderer::OpenGLFrameBuffer(nullptr,true);}
};
IVideo *gl_CreateVideo(){return new PinVideo();}
extern "C" int pin_main(int,char**){
  boot=pin_time_us();
  pin_log("UZ entry e802644 AArch64");
  progdir="/uz/";
  const char *content = pin_engine_content(0);
  char iwad[384];
  if(!content || !*content || strcmp(pin_engine_format(),"doom-wad") ||
     snprintf(iwad,sizeof iwad,"/game/%s",content)>=(int)sizeof iwad){
    pin_log("UZDoom requires a Doom WAD cart");
    return 0;
  }
  if(!mount_archive("uzdoom.pk3")||!mount_archive("game_support.pk3")){
     pin_log("UZDoom package resources missing");
     return 1;
  }
  pin_log("UZ launching %.100s from %.110s",pin_engine_game_id(),iwad);
  const char *args[]={"/uz/uzdoom","-iwad",iwad,"-noautoload","-nojoy",
    "-savedir","/save/uzdoom/","-config","/save/uzdoom/uzdoom.ini",
    "+vid_preferbackend","2","+vid_rendermode","4","+r_multithreaded","0",
    "+r_scene_multithreaded","0","+gl_multithread","0","+r_noaccel","0",
    "+screenblocks","10","+wipetype","0",nullptr};
  Args=new FArgs(int(sizeof(args)/sizeof(*args))-1,const_cast<char**>(args));
  I_StartupJoysticks();
  int rc=GameMain();
  pin_log("UZ game returned %d",rc);
  pin_exit(rc);
}
#include <SDL2/SDL.h>
#include "widgets/themedata.h"
Colorf Theme::accent{};
CVAR(Int,ui_preferred_theme,0,CVAR_GLOBALCONFIG|CVAR_ARCHIVE);
const char *GetDataPath(){return "/uz/";}
const char *GetConfigPath(){return "/save/uzdoom/";}
void I_SetWindowTitle(const char*){}
bool HoldingQueryKey(const char*){return false;}
void ProcessSDLWindowEvent(const SDL_WindowEvent&){}
const char *SDL_GetCurrentVideoDriver(){return "Pinstant";}
const char *SDL_GetError(){return "Pinstant";}
extern "C" const char *ZMusic_GetLastError(){return "Unsupported music format";}
static int keycode(int i){
 if(i>=4&&i<=29)return 'a'+i-4;
 if(i>=30&&i<=38)return '1'+i-30;
 if(i==39)return '0';
 if(i==40)return SDLK_RETURN;
 if(i==41)return SDLK_ESCAPE;
 if(i==44)return SDLK_SPACE;
 if(i==42)return SDLK_BACKSPACE;
 if(i==43)return SDLK_TAB;
 return SDL_SCANCODE_TO_KEYCODE(i);
}
int SDL_PollEvent(SDL_Event* e){
 static bool prev[232],now[232];
 static int index=232, pendingChar=0;
 if(pendingChar) {
    memset(e,0,sizeof(*e));e->type=SDL_TEXTINPUT;e->text.text[0]=pendingChar;
    pendingChar=0;return 1;
 }
 if(index==232){
   pin_input_update();
   if(pin_quit_requested())pin_exit(0);
   for(int i=0;i<232;i++)now[i]=pin_key_down(i);
   for(int sl=0;sl<PIN_PAD_SLOTS;++sl){
   now[SDL_SCANCODE_ESCAPE]|=pin_pad_down(sl,PIN_PAD_START)||pin_pad_down(sl,PIN_PAD_B);
   if(GUICapture){
      now[SDL_SCANCODE_RETURN]|=pin_pad_down(sl,PIN_PAD_A);
      now[SDL_SCANCODE_UP]|=pin_pad_axis(sl,PIN_PAD_AXIS_LY)<-16000;
      now[SDL_SCANCODE_DOWN]|=pin_pad_axis(sl,PIN_PAD_AXIS_LY)>16000;
      now[SDL_SCANCODE_LEFT]|=pin_pad_axis(sl,PIN_PAD_AXIS_LX)<-16000;
      now[SDL_SCANCODE_RIGHT]|=pin_pad_axis(sl,PIN_PAD_AXIS_LX)>16000;
   }

   now[SDL_SCANCODE_UP]|=pin_pad_down(sl,PIN_PAD_UP);
   now[SDL_SCANCODE_DOWN]|=pin_pad_down(sl,PIN_PAD_DOWN);
   now[SDL_SCANCODE_LEFT]|=pin_pad_down(sl,PIN_PAD_LEFT);
   now[SDL_SCANCODE_RIGHT]|=pin_pad_down(sl,PIN_PAD_RIGHT);
   if(GUICapture)continue;
   now[SDL_SCANCODE_Q]|=pin_pad_down(sl,PIN_PAD_LB);
   now[SDL_SCANCODE_R]|=pin_pad_down(sl,PIN_PAD_RB);
   now[SDL_SCANCODE_TAB]|=pin_pad_down(sl,PIN_PAD_BACK);
   now[SDL_SCANCODE_F5]|=pin_pad_down(sl,PIN_PAD_LS);
   now[SDL_SCANCODE_F3]|=pin_pad_down(sl,PIN_PAD_RS);
   now[SDL_SCANCODE_LSHIFT]|=pin_pad_down(sl,PIN_PAD_LT)||pin_pad_axis(sl,PIN_PAD_AXIS_LT)>9500;
   now[SDL_SCANCODE_LCTRL]|=pin_pad_down(sl,PIN_PAD_RT);
   now[SDL_SCANCODE_SPACE]|=pin_pad_down(sl,PIN_PAD_A);
   now[SDL_SCANCODE_LCTRL]|=pin_pad_axis(sl,PIN_PAD_AXIS_RT)>8000 || pin_pad_down(sl,PIN_PAD_Y);
   now[SDL_SCANCODE_W]|=pin_pad_axis(sl,PIN_PAD_AXIS_LY)<-9500;
   now[SDL_SCANCODE_S]|=pin_pad_axis(sl,PIN_PAD_AXIS_LY)>9500;
   now[SDL_SCANCODE_A]|=pin_pad_axis(sl,PIN_PAD_AXIS_LX)<-9500;
   now[SDL_SCANCODE_D]|=pin_pad_axis(sl,PIN_PAD_AXIS_LX)>9500;
   now[SDL_SCANCODE_LEFT]|=pin_pad_axis(sl,PIN_PAD_AXIS_RX)<-9500;
   now[SDL_SCANCODE_RIGHT]|=pin_pad_axis(sl,PIN_PAD_AXIS_RX)>9500;
   now[SDL_SCANCODE_SPACE]|=pin_pad_down(sl,PIN_PAD_X);
   }
   index=4;
 }
 while(index<232){
    int i=index++;
    if(now[i]==prev[i])continue;
    prev[i]=now[i];memset(e,0,sizeof(*e));
    e->type=now[i]?SDL_KEYDOWN:SDL_KEYUP;
    e->key.state=now[i]?SDL_PRESSED:SDL_RELEASED;
    e->key.keysym.sym=keycode(i);
    if(GUICapture && now[i] && e->key.keysym.sym>=32 && e->key.keysym.sym<127){
        pendingChar=e->key.keysym.sym;
        if((now[SDL_SCANCODE_LSHIFT]||now[SDL_SCANCODE_RSHIFT]) && pendingChar>='a' && pendingChar<='z')
            pendingChar-='a'-'A';
    }
    e->key.keysym.scancode=(SDL_Scancode)i;

    return 1;
 }
 return 0;
}

void setGlVersion(double v) {pin_log("UZ GL version x10 %d",(int)(v*10));}
extern "C" int (isalnum)(int i) noexcept {return ((unsigned)i-'0'<10)||((unsigned)(i|32)-'a'<26);}

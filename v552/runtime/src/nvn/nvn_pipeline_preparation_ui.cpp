#include "pipeline_preparation.h"
#include <nx/runtime.h>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace nx::nvn {
namespace {
struct State {
    std::atomic<bool> cancel=false,finished=false;
    std::mutex lock;
    PipelinePreparationProgress progress;
    int result=1;
};
#ifdef _WIN32
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM w,LPARAM l){
    auto* state=reinterpret_cast<State*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){state=static_cast<State*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));}
    if(state&&(message==WM_CLOSE||(message==WM_COMMAND&&LOWORD(w)==IDCANCEL))){state->cancel=true;return 0;}
    return DefWindowProcW(window,message,w,l);
}
#endif
}
int prepare_known_pipelines_ui(bool resident){
    State state;
    auto run=[&](){
        try{state.result=prepare_known_pipelines(state.cancel,[&](PipelinePreparationProgress p){
            std::lock_guard guard(state.lock);state.progress=p;
            if(p.done==0||p.done==p.total||p.done%16==0){
                std::printf("SP2_PIPELINE_PROGRESS\t%u\t%u\t%u\t%u\t%u\n",p.done,p.total,p.built,p.skipped,p.failed);std::fflush(stdout);
            }
        },resident);}
        catch(const std::exception& e){nx::log("pipeline preparation failed: %s",e.what());state.result=1;}
        state.finished=true;
    };
    const char* ui=std::getenv("NX_PIPELINE_PREPARE_UI");
    if(ui&&ui[0]=='0'){run();return state.result;}
#ifdef _WIN32
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW cls{};cls.hInstance=instance;cls.lpfnWndProc=procedure;cls.lpszClassName=L"Sp2KnownPipelines";cls.hCursor=LoadCursor(nullptr,IDC_ARROW);cls.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);RegisterClassW(&cls);
    HWND window=CreateWindowExW(WS_EX_DLGMODALFRAME,cls.lpszClassName,L"Splatoon 2 - Preparing graphics pipelines",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,700,300,nullptr,nullptr,instance,&state);
    if(!window){nx::log("pipeline preparation: could not create progress window");return 1;}
    HWND label=CreateWindowExW(0,L"STATIC",L"Reading known pipeline combinations...",WS_CHILD|WS_VISIBLE,24,22,640,180,window,nullptr,instance,nullptr);
    HWND button=CreateWindowExW(0,L"BUTTON",L"Cancel",WS_CHILD|WS_VISIBLE|WS_TABSTOP|BS_DEFPUSHBUTTON,500,210,150,32,window,reinterpret_cast<HMENU>(IDCANCEL),instance,nullptr);
    for(HWND control:{label,button})SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
    ShowWindow(window,SW_SHOW);UpdateWindow(window);
    std::thread worker(run);
    while(!state.finished){
        MSG message;while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){
            if(message.message==WM_QUIT)state.cancel=true;
            else if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
        }
        PipelinePreparationProgress p;{std::lock_guard guard(state.lock);p=state.progress;}
        wchar_t text[640];std::swprintf(text,std::size(text),
            L"%ls\n\nKnown combinations: %u / %u\nBuilt: %u   Unavailable: %u   Failed: %u\n\n"
            L"Preparing these combinations for your GPU and driver.\n"
            L"New combinations can still be prepared when first encountered.\n\n"
            L"Cancel waits for the current pipeline to finish and does not start the game.",
            state.cancel?L"Cancelling after the current pipeline...":L"Preparing known graphics pipelines...",p.done,p.total,p.built,p.skipped,p.failed);
        SetWindowTextW(label,text);if(state.cancel)EnableWindow(button,FALSE);Sleep(50);
    }
    worker.join();DestroyWindow(window);
#else
    run();
#endif
    return state.result;
}
}

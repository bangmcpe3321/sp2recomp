#pragma once
namespace nx::plat {
// Window-thread policy. Focus events prevent recapture during deactivation even
// if GetForegroundWindow still reports the game while Windows dispatches them.
struct MouseAutoCapture {
    bool focused=false, closing=false;
    unsigned suspended=0;
    void suspend(){++suspended;}
    void resume(){if(suspended)--suspended;}
    bool wanted(bool enabled,bool foreground,bool iconic,bool panel)const{
        return enabled&&focused&&!closing&&!suspended&&foreground&&!iconic&&!panel;
    }
};
}

unsigned physicalButtons(const XINPUT_GAMEPAD& g){
    constexpr WORD bits[]={0,1,8,2,4,XINPUT_GAMEPAD_Y,XINPUT_GAMEPAD_B,XINPUT_GAMEPAD_A,XINPUT_GAMEPAD_X,
        XINPUT_GAMEPAD_LEFT_SHOULDER,0,XINPUT_GAMEPAD_RIGHT_SHOULDER,0,XINPUT_GAMEPAD_BACK,0,
        XINPUT_GAMEPAD_START,XINPUT_GAMEPAD_LEFT_THUMB,XINPUT_GAMEPAD_RIGHT_THUMB};
    unsigned buttons=0;
    for(unsigned i=1;i<18;++i)if(g.wButtons&bits[i])buttons|=1u<<i;
    if(g.bLeftTrigger>42)buttons|=1u<<10;
    if(g.bRightTrigger>42)buttons|=1u<<12;
    return buttons;
}
void padSample(const XINPUT_GAMEPAD& g,const unsigned* masks,TC4Input& out){
    out.connected=true;
    out.physical|=physicalButtons(g);
    unsigned used=0;
    for(unsigned i=0;i<5;++i){
        used|=masks[i];
        if(out.physical&masks[i])out.held|=1u<<i;
    }
    if(out.x || out.y)return;
    const auto mag=[](double x,double y){return x*x+y*y;};
    const bool right=mag(g.sThumbRX,g.sThumbRY)>mag(g.sThumbLX,g.sThumbLY);
    out.x=(right?g.sThumbRX:g.sThumbLX)/32768.;
    out.y=-(right?g.sThumbRY:g.sThumbLY)/32768.;
    const unsigned d=out.physical & ~used & 30;
    if(d){
        out.x=(int(bool(d&4))-int(bool(d&16)))*.68;
        out.y=(int(bool(d&8))-int(bool(d&2)))*.68;
    }
}

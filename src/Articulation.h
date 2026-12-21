#pragma once
// Inside kasane. The frication generator has one envelope for the whole chord.
// Detect an ending by comparing the current high bands with their own slower
// envelopes. This never changes the shared analysis, pitch or memory paths.
struct Articulation {
    int falling=0, hold=0, depth=0, left=0;
    float amount=0, step=0;

    void observe(float fast,float slow,float unvoiced,float air,int hop){
        const bool ending=air>.002f && unvoiced>.07f && fast<.10f*slow;
        if(!ending)falling=0;
        else if(falling<3)++falling;

        if(falling==2)hold=8;
        else if(hold>0)--hold;
        // Do not keep the attenuation open over a renewed frication.
        if(fast>.60f*slow)hold=0;
        int next=depth;
        if(hold)next=depth<2?depth+2:4;
        else if(depth>0)--next;
        if(next!=depth){
            depth=next;
            left=hop;
            step=(.25f*depth-amount)/hop;
        }
    }

    float gain(){
        if(left){
            amount+=step;
            if(--left==0)amount=.25f*depth;
        }
        return 1.f-.82f*amount;
    }
};

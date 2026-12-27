#ifndef RTR_LIGHTING_EVIDENCE_HLSLI
#define RTR_LIGHTING_EVIDENCE_HLSLI

// DIRECT_GAIN reconstruction alpha only. Keep in sync with LightingEvidence.Direct.
static const uint RtrEvidenceUnresolved=0u;
static const uint RtrEvidenceIntegrated=64u;
static const uint RtrEvidenceCurrentOnly=128u;
static const uint RtrEvidenceOrdinary=255u;

float RtrDirectEvidenceAlpha(uint code){return float(code)/255.0;}
uint RtrDirectEvidenceCode(float alpha){
    return alpha>=0.0&&alpha<=1.0?uint(floor(alpha*255.0+.5)):RtrEvidenceUnresolved;
}
bool RtrDirectEvidenceReusable(float alpha){
    uint code=RtrDirectEvidenceCode(alpha);
    return code==RtrEvidenceOrdinary||code==RtrEvidenceIntegrated;
}
bool RtrDirectEvidenceUsable(float alpha,bool reusedPacket){
    return RtrDirectEvidenceReusable(alpha)||(!reusedPacket&&RtrDirectEvidenceCode(alpha)==RtrEvidenceCurrentOnly);
}
bool RtrDirectEvidenceDetailEligible(float alpha){return RtrDirectEvidenceCode(alpha)==RtrEvidenceOrdinary;}

// Top-down physical texel order. The caller adds any exact-projection jitter separately.
float2 RtrLightingGridToNdc(float2 edgePixel,float2 extent){
    return edgePixel/extent*float2(2,-2)+float2(-1,1);
}
#endif

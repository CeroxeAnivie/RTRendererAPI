// Shared by the contour producer, display-centre classifier and CPU contract test.
bool RtrProbeSunLink(bool lit,bool crossing,bool adjacent){
    return lit||crossing||adjacent;
}

bool RtrInteriorShadow(float state,float profile){
    // Only a positive segment packet with both endpoint bits and an interior gap.
    if(state!=1.5f||!(profile>=257.f&&profile<511.f))return false;
    unsigned int mask=(unsigned int)profile;
    return profile==float(mask)&&(mask&257u)==257u;
}

// Opposite measured endpoints on THIS link, not an unrelated shadow
// elsewhere in the neighbourhood. Zero and packed display records abstain.
bool RtrShadowTransition(float a,float b){
    bool litA=a==1.f||a==1.5f, darkA=a==-1.f||a==-1.5f;
    bool litB=b==1.f||b==1.5f, darkB=b==-1.f||b==-1.5f;
    return (litA&&darkB)||(darkA&&litB);
}

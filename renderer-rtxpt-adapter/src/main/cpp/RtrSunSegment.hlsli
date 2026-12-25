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

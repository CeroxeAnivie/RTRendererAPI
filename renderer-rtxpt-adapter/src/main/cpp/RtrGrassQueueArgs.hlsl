ByteAddressBuffer t_GrassCount : register(t22);
RWByteAddressBuffer u_GrassArgs : register(u23);
[numthreads(1,1,1)]
void main(){
    uint groups=(t_GrassCount.Load(0)+6)/7;
    u_GrassArgs.Store3(0,uint3(min(1024u,groups),(groups+1023)/1024,1));
}

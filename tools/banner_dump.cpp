#include <cstdio>
#include "f54_most.h"
using namespace entryevo;
int main(){ std::uint16_t n=0;
 auto calls=f54_gear_frame_calls(f54_default_handles(),5,&n,'4',117,73,11,9,"SPORT",2);
 for(auto&c:calls){
  if(c.function==kHudSetFillColor){ std::printf("C"); for(auto b:c.data) std::printf(" %u",(unsigned)b); std::printf("\n"); }
  if(c.function!=kHudAddPolygon)continue; int k=c.data[5]; std::printf("P");
  for(int i=0;i<k;i++) std::printf(" %d %d",(c.data[6+i*4]<<8)|c.data[7+i*4],(c.data[8+i*4]<<8)|c.data[9+i*4]); std::printf("\n"); } }

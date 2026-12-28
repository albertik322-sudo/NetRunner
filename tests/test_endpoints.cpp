#include "ApplicationServices.h"
#include "Peripherals.h"
#include "Telnet.h"
#include <iostream>
#include <cstdlib>
#include <cmath>

using namespace net;
static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<__FILE__<<" line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(){
#include "AppWire.inc"
#include "IoTWire.inc"
#include "PrintWire.inc"
#include "MediaWire.inc"
#include "VideoWire.inc"
    std::cout<<checks<<" endpoint checks, "<<failures<<" failures\n";
    return failures?1:0;
}

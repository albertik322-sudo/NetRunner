#include "WindowSizing.h"
#include <iostream>

static int checks=0,failures=0;
#define EXPECT(expr) do{++checks;if(!(expr)){std::cerr<<"FAIL line "<<__LINE__<<": "<<#expr<<"\n";++failures;}}while(false)
int main(){
    using namespace windowSizing;
    EXPECT(!mixedRefresh({})&&!mixedRefresh({0,144}));
    EXPECT(!mixedRefresh({60,59.94})&&!mixedRefresh({144,144,144}));
    EXPECT(mixedRefresh({60,144})&&mixedRefresh({144,0,120,144}));
    EXPECT(minimum(QSize(1920,1032))==QSize(1050,660));
    EXPECT(minimum(QSize(1080,728))==QSize(1048,660));
    EXPECT(initial(QSize(1920,1032),QSize(480,380))==QSize(1050,660));
    for(auto display:{QSize(1366,768),QSize(1920,1080),QSize(1280,720),QSize(2560,1440),
                      QSize(3840,2160),QSize(1280,1024),QSize(1080,1920),QSize(3440,1440)}){
        for(double dpi:{1.,1.25,1.5,1.75,2.,2.25,2.5,3.}){
            auto work=display/dpi-QSize(0,48);
            auto min=minimum(work),bounds=limit(work);
            EXPECT(min.width()<=1050&&min.height()<=660);
            EXPECT(min.width()+32<=work.width()&&min.height()+60<=work.height());
            for(auto old:{QSize(),QSize(390,210),QSize(1780,950),QSize(3840,2100)}){
                auto size=initial(work,old);
                EXPECT(size.width()>=min.width()&&size.height()>=min.height());
                EXPECT(size.width()<=bounds.width()&&size.height()<=bounds.height());
            }
        }
    }
    std::cout<<checks<<" checks, "<<failures<<" failures\n";
    return failures?1:0;
}

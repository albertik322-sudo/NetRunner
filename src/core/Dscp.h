#pragma once
#include <charconv>
#include <string>
namespace net::ds {
inline int parse(std::string s){
    for(auto& c:s)if(c>='A'&&c<='Z')c+='a'-'A';
    if(s=="ef")return 46;
    if(s=="va")return 44;
    if(s=="le")return 1;
    if(s=="default"||s=="be")return 0;
    if(s.size()==3&&s[0]=='c'&&s[1]=='s'&&s[2]>='0'&&s[2]<='7')return 8*(s[2]-'0');
    if(s.size()==4&&s[0]=='a'&&s[1]=='f'&&s[2]>='1'&&s[2]<='4'&&s[3]>='1'&&s[3]<='3')
        return 8*(s[2]-'0')+2*(s[3]-'0');
    if(s.empty()||s.front()<'0'||s.front()>'9')return -1;
    int n;const auto end=s.data()+s.size();auto r=std::from_chars(s.data(),end,n);
    return r.ec==std::errc{}&&r.ptr==end&&n<=63?n:-1;
}
inline std::string name(int value){
    if(value==46)return "ef";
    if(value==44)return "va";
    if(value==1)return "le";
    if(!value)return "default";
    if(value%8==0)return "cs"+std::to_string(value/8);
    if(value>=10&&value<=38&&value%2==0)return "af"+std::to_string(value/8)+std::to_string(value%8/2);
    return std::to_string(value);
}
inline int precedence(const std::string& value){
    constexpr const char* names[]={"routine","priority","immediate","flash","flash-override","critical","internet","network"};
    for(int i=0;i<8;i++)if(value==names[i]||value==std::to_string(i))return i;
    return -1;
}
}

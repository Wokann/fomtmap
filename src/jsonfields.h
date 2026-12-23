#pragma once
#include <QStringList>
#include <stdexcept>
namespace JsonFields {
// Locate a direct child in an already validated document, retaining original whitespace and ordering.
struct Span { int at,length; };
inline Span field(const QByteArray &data,QStringList keys)
{
    int start=0,end=data.size();
    for (const auto &key:keys) {
        int depth=0;
        bool found=false;
        for (int i=start;i<end;++i) {
            if (data[i]=='{' || data[i]=='[') ++depth;
            else if (data[i]=='}' || data[i]==']') --depth;
            else if (data[i]=='"') {
                const int j=data.indexOf('"',i+1);
                if (!(j>i)) throw std::runtime_error(key.toStdString());
                if (depth==1 && data.mid(i+1,j-i-1)==key.toUtf8()) {
                    int k=j+1;
                    while (k<end && isspace(uchar(data[k]))) ++k;
                    if (k<end && data[k]==':') {
                        ++k;
                        while (k<end && isspace(uchar(data[k]))) ++k;
                        start=k;
                        int nesting=0;
                        for (;k<end;++k) {
                            if (data[k]=='[' || data[k]=='{') ++nesting;
                            else if (data[k]==']' || data[k]=='}') --nesting;
                            if (nesting<0 || (!nesting && data[k]==',')) break;
                        }
                        end=k;
                        while (end>start && isspace(uchar(data[end-1]))) --end;
                        found=true;
                        break;
                    }
                }
                i=j;
            }
        }
        if (!(found)) throw std::runtime_error(key.toStdString());
    }
    return {start,end-start};
}
inline void replace(QByteArray &data,QStringList keys,QByteArray value)
{
    auto span=field(data,keys);
    data.replace(span.at,span.length,value);
}
}

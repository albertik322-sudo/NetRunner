#pragma once
#include <QScreen>
#include <QWindow>
#include <algorithm>

// Qt screen geometries are already in logical pixels, even for mixed-DPI
// monitors. Reserve room for the Windows title bar and frame on a restored
// window. High scaling must never force the resize limit beyond the desktop.
namespace windowSizing {
inline QSize limit(QSize workArea){
    return {std::max(1,workArea.width()-32),std::max(1,workArea.height()-60)};
}
inline QSize minimum(QSize workArea){
    return QSize(1050,660).boundedTo(limit(workArea));
}
inline QSize initial(QSize workArea,QSize saved={}){
    const auto requested=saved.isValid()&&!saved.isEmpty()?saved:QSize(1500,870);
    return requested.expandedTo(minimum(workArea)).boundedTo(limit(workArea));
}
inline void apply(QWindow* window,QScreen* screen){
    if(!screen)return;
    const auto area=screen->availableGeometry();
    auto floor=minimum(area.size());
    if(window->minimumSize()!=floor)window->setMinimumSize(floor);
}
}

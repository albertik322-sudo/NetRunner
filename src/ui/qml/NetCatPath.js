.pragma library

// All points are sprite centres in the viewport. Only the walkable area
// depends on the camera. Nothing here changes the simulated network.
function map(width,height,top,bottom,w,h,boxes,segments,visits) {
    const area={width:width,height:height,w:w,h:h,
                left:w/2+5,right:width-w/2-14,top:top+h/2+7,bottom:height-bottom-h/2-4,
                boxes:[],lines:segments,visits:visits,step:16}
    let span=area.right-area.left,rise=area.bottom-area.top
    if(span<0||rise<0)return null
    // Inflate obstacles by the footprint of the head, feet and dismiss button.
    for(let b of boxes){
        if(b.x2<0||b.y2<0||b.x1>width||b.y1>height)continue
        area.boxes.push({l:b.x1-w*.45-8,r:b.x2+w*.45+4,t:b.y1-h*.49-4,b:b.y2+h*.5+7})
    }
    // A coarse, bounded map is rebuilt on layout changes only. Long lines
    // are soft obstacles. The cat can pass underneath but avoids stopping there.
    area.step=Math.max(16,Math.ceil(Math.sqrt(span*rise/4100)))
    let cols=area.cols=Math.floor(span/area.step)+1,rows=area.rows=Math.floor(rise/area.step)+1
    let x0=area.x0=area.left+(span-(cols-1)*area.step)/2,y0=area.y0=area.top+(rise-(rows-1)*area.step)/2
    let grid=area.grid=new Uint8Array(cols*rows)
    function mark(x1,y1,x2,y2,value){
        const low=Math.max(0,Math.ceil((x1-x0)/area.step)),high=Math.min(cols-1,Math.floor((x2-x0)/area.step))
        const first=Math.max(0,Math.ceil((y1-y0)/area.step)),last=Math.min(rows-1,Math.floor((y2-y0)/area.step))
        for(let y=first;y<=last;y++)for(let x=low;x<=high;x++)grid[y*cols+x]|=value
    }
    for(let box of area.boxes)mark(box.l,box.t,box.r,box.b,1)
    for(let s of segments){
        let dx=s.x2-s.x1,dy=s.y2-s.y1
        // Clip the sampling interval before iterating across an off-screen line.
        let range=clip(s.x1,s.y1,dx,dy,-w,width+w,-h,height+h)
        if(!range)continue
        let n=Math.max(1,Math.ceil((range.end-range.start)*Math.max(Math.abs(dx),Math.abs(dy))/area.step))
        for(let i=0;i<=n;i++){
            let f=range.start+(range.end-range.start)*i/n
            let x=s.x1+dx*f,y=s.y1+dy*f
            mark(x-w*.48,y-h*.51,x+w*.48,y+h*.51,2)
        }
    }
    return area
}
function clip(x,y,dx,dy,left,right,top,bottom){
    let a=0,b=1
    if(!dx){if(x<left||x>right)return null}
    else{
        let p=(left-x)/dx,q=(right-x)/dx
        a=Math.max(a,Math.min(p,q));b=Math.min(b,Math.max(p,q))
    }
    if(!dy){if(y<top||y>bottom)return null}
    else{
        let p=(top-y)/dy,q=(bottom-y)/dy
        a=Math.max(a,Math.min(p,q));b=Math.min(b,Math.max(p,q))
    }
    return a<=b?{start:a,end:b}:null
}
function free(area,x,y){
    if(!area||x<area.left||x>area.right||y<area.top||y>area.bottom)return false
    for(let b of area.boxes)if(x>=b.l&&x<=b.r&&y>=b.t&&y<=b.b)return false
    return true
}
function clear(area,from,to){
    for(let b of area.boxes){
        if(Math.max(from.x,to.x)<b.l||Math.min(from.x,to.x)>b.r||
           Math.max(from.y,to.y)<b.t||Math.min(from.y,to.y)>b.b)continue
        if(clip(from.x,from.y,to.x-from.x,to.y-from.y,b.l,b.r,b.t,b.b))return false
    }
    return true
}
function point(area,i){
    return {x:area.x0+(i%area.cols)*area.step,y:area.y0+Math.floor(i/area.cols)*area.step}
}
function nearest(area,goal,avoidWire,from){
    if(!area)return -1
    let best=Infinity,index=-1
    for(let i=0;i<area.grid.length;i++){
        if(area.grid[i]&1)continue
        let p=point(area,i),dx=goal.x-p.x,dy=goal.y-p.y
        let d=dx*dx+dy*dy+(avoidWire&&area.grid[i]&2?150*150:0)
        if(d>=best||from&&!clear(area,from,p))continue
        index=i;best=d
    }
    return index
}
function rest(area,goal){
    const i=nearest(area,goal,true,null)
    return i<0?null:point(area,i)
}
// Walk in from the corner nearest the previous position. Only test the
// perimeter, even if a single drag moved us thousands of cells away.
function approach(area,from){
    if(!area)return null
    const w=area.w,h=area.h,width=area.width,height=area.height
    const dx=from.x-width/2,dy=from.y-height/2
    const sx=dx<0?-1:1,sy=dy<0?-1:1
    const left=from.x<=-w/2,right=from.x>=width+w/2
    const above=from.y<=-h/2,below=from.y>=height+h/2
    if(!left&&!right&&!above&&!below){
        // A paw or tail is still visible. Start right there, never jump
        // to an entrance on another part of the screen.
        const goal={x:Math.min(area.right-w*.3,Math.max(area.left+w*.3,from.x)),
                    y:Math.min(area.bottom-h*.3,Math.max(area.top+h*.3,from.y))}
        const i=nearest(area,goal,true,from)
        if(i>=0)return {from:from,path:[point(area,i)]}
        // A newly placed device can cover the old centre. Find another
        // entrance on this edge instead of walking through that device.
    }
    const horizontal=!(above||below)?(left||right||Math.abs(dx)/width>=Math.abs(dy)/height):
                     (left||right)&&Math.abs(dx)/width>=Math.abs(dy)/height
    const cornerX=sx<0?area.left:area.right,cornerY=sy<0?area.top:area.bottom
    let best=Infinity,entrance=null
    function test(i,x,y){
        if(area.grid[i]&1)return
        const gate=point(area,i)
        // Prefer the departing edge, then the adjoining edge. A solid
        // obstacle across the outside leg must also block that entrance.
        const order=x*sx+y*sy<0?2:(!!x===horizontal?0:1)
        const score=order*(width+height)+Math.abs(gate.x-cornerX)+Math.abs(gate.y-cornerY)+
                    (area.grid[i]&2?90:0)
        if(score>=best)return
        const start={x:x<0?-w/2-2:x>0?width+w/2+2:gate.x,
                     y:y<0?-h/2-2:y>0?height+h/2+2:gate.y}
        if(!clear(area,start,gate))return
        best=score
        entrance={from:start,path:[gate]}
    }
    for(let i=0;i<area.rows;i++){
        test(i*area.cols,-1,0)
        test((i+1)*area.cols-1,1,0)
    }
    for(let i=0;i<area.cols;i++){
        test(i,0,-1)
        test((area.rows-1)*area.cols+i,0,1)
    }
    if(!entrance)return null
    const gate=entrance.path[0]
    // Take a few more steps into the room, preferring a spot clear of cables.
    const goal={x:gate.x+(gate.x<width/2?1:-1)*w*.55,y:gate.y+(gate.y<height/2?1:-1)*h*.3}
    const i=nearest(area,goal,true,gate)
    if(i>=0){
        const end=point(area,i),d=Math.hypot(end.x-gate.x,end.y-gate.y)
        if(d>8&&d<=w){
            if(clear(area,entrance.from,end))entrance.path[0]=end
            else entrance.path.push(end)
        }
    }
    return entrance
}
function landing(area,from,height){
    if(!area)return null
    // Prefer a small drop straight down. Above a device, let the cat fall
    // a little to the side. Never snap to a high ledge just to miss a cable.
    let targetY=Math.min(area.bottom,from.y+height*.41)
    let best=Infinity,spot=null
    for(let i=0;i<area.grid.length;i++){
        if(area.grid[i]&1)continue
        let p=point(area,i),dx=from.x-p.x,dy=p.y-from.y
        if(dy<Math.min(14,(area.bottom-from.y)*.65)||dy>height*.95||Math.abs(dx)>height*1.12)continue
        let score=dx*dx+Math.pow(targetY-p.y,2)+(area.grid[i]&2?56*56:0)
        if(score<best){best=score;spot=p}
    }
    if(!spot){
        // A densely packed corner can have no floor below the pointer.
        // Look along the same vertical first, then use the nearest open cell.
        for(let y=targetY;y>from.y+4;y-=2){
            if(free(area,from.x,y))return {x:from.x,y:y}
        }
        let i=nearest(area,{x:from.x,y:targetY},false,null)
        if(i>=0)spot=point(area,i)
    }
    return spot
}
function route(area,from,goal){
    if(!area||!free(area,from.x,from.y))return []
    const start=nearest(area,from,false,from)
    if(start<0)return []
    let queue=[start],came=new Int32Array(area.grid.length)
    came[start]=-1
    let best=Infinity,target=-1
    for(let k=0;k<queue.length;k++){
        let at=queue[k],p=point(area,at),x=at%area.cols
        let dx=p.x-goal.x,dy=p.y-goal.y
        let score=dx*dx+dy*dy+(area.grid[at]&2?220*220:0)
        if(score<best&&Math.abs(p.x-from.x)+Math.abs(p.y-from.y)>72){best=score;target=at}
        for(let next of [x?at-1:-1,x<area.cols-1?at+1:-1,at-area.cols,at+area.cols]){
            if(next<0||next>=came.length||came[next]||area.grid[next]&1)continue
            // All hard obstacles are inflated by more than a grid step.
            came[next]=at+1;queue.push(next)
        }
    }
    if(target<0)return []
    let reverse=[]
    for(let i=target;i>=0;i=came[i]-1)reverse.push(point(area,i))
    let path=[],p=from
    // Remove grid corners only with a clear line of sight. This makes the
    // kitten walk diagonally through open space without cutting across a PC.
    for(let end=reverse.length;end>0;){
        let i=0
        while(i<end&&!clear(area,p,reverse[i]))i++
        if(i===end)return []
        p=reverse[i];path.push(p);end=i
    }
    return path
}
function destination(area,from,trip){
    if(!area)return null
    const width=area.right-area.left,height=area.bottom-area.top
    if(area.visits.length&&trip%3!==2){
        let v=area.visits[trip%area.visits.length]
        if(Math.hypot(v.x-from.x,v.y-from.y)>85)return v
    }
    let fx=from.x<(area.left+area.right)/2 ? .81 : .19
    return {x:area.left+width*fx,y:area.top+height*[.25,.78,.47,.86,.18][trip%5]}
}

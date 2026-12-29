.pragma library

// All dynamic actions resolve against the learner's devices. Numbers in this
// file are stable IDs of the built-in exercises, never row or palette indices.
function wire(links,a,b){
    return links.find(l=>(l.a===a&&l.b===b)||(l.a===b&&l.b===a))
}
// All examples below are proposals. None of their literals is a pass condition.
// Use arithmetic, not signed bitwise shifts, for the high half of IPv4.
function numberOf(ip){
    let parts=String(ip||"").split(".")
    if(parts.length!==4||!parts.every(n=>/^(0|[1-9]\d{0,2})$/.test(n)&&Number(n)<=255))return -1
    return parts.reduce((value,n)=>value*256+Number(n),0)
}
function dotted(n){
    return [16777216,65536,256,1].map(div=>Math.floor(n/div)%256).join(".")
}
function bounds(port){
    const ip=numberOf(port?.ip),prefix=Number(port?.prefix)
    if(ip<=0||prefix<1||prefix>32||!Number.isInteger(prefix))return null
    const size=Math.pow(2,32-prefix),start=Math.floor(ip/size)*size
    return {start:start,first:start+(prefix<31?1:0),last:start+size-(prefix<31?2:1),prefix:prefix,
            network:dotted(start)+"/"+prefix}
}
function validIn(range,ip){
    const n=numberOf(ip)
    return !!range&&range.first<=n&&n<=range.last
}
function neighbors(a,b){
    const range=bounds(a)
    return !!range&&Number(b?.prefix)===range.prefix&&a.ip!==b.ip&&validIn(range,a.ip)&&validIn(range,b.ip)
}
function occupied(devices,sim,ignore){
    const used={}
    for(const d of devices){
        if(d.id===ignore)continue
        if(d.ip)used[d.ip]=true
        if(d.type==="router"||d.modules||d.type==="server"){
            for(const p of sim.info(d.id).ports||[])if(p.ip)used[p.ip]=true
        }
    }
    return used
}
function freeIn(range,used,current,proposal){
    if(!range)return ""
    function fits(ip){return validIn(range,ip)&&!used[ip]}
    if(fits(current))return current
    if(fits(proposal))return proposal
    const sample=dotted(range.start+Math.max(1,numberOf(proposal)%256))
    if(fits(sample))return sample
    // A free address must occur within one more try than the number in use.
    for(let i=range.first;i<=range.last;++i)if(!used[dotted(i)])return dotted(i)
    return ""
}
function first(info,id){return (info(id)?.ports||[])[0]||{}}
function byCable(info,links,id,other){
    const link=wire(links,id,other)
    if(!link)return null
    const name=link.a===id?link.pa:link.pb
    return (info(id)?.ports||[]).find(p=>p.name===name)||null
}
function poolNic(server){
    const ports=server?.ports||[]
    return ports.find(p=>p.name===server.services?.dhcpPort)||ports[0]||{}
}
function poolExample(server,initial){
    const svc=server.services||{},nic=poolNic(server),range=bounds(nic)
    if(!range||nic.dhcp)return Object.assign({},initial)
    const address=numberOf(nic.ip)
    if(svc.dhcp&&Number(svc.prefix)===range.prefix&&validIn(range,svc.from)&&validIn(range,svc.to)&&
            numberOf(svc.to)>numberOf(svc.from)&&!(numberOf(svc.from)<=address&&address<=numberOf(svc.to)))
        return {dhcp:true,from:svc.from,to:svc.to,prefix:range.prefix}
    let start=range.start+100,end=range.start+150
    if(end>range.last||start<=address&&address<=end){
        const left=address-range.first,right=range.last-address
        start=right>=left?address+1:range.first
        end=Math.min(start+50,right>=left?range.last:address-1)
    }
    if(end-start<1)return null
    return {dhcp:true,from:dotted(start),to:dotted(end),prefix:range.prefix}
}
function serverExample(server){
    const svc=server?.services||{},nic=poolNic(server)
    const pool=svc.dhcp?bounds({ip:svc.from,prefix:svc.prefix}):null
    const range=pool||bounds(nic)||bounds({ip:"10.8.0.5",prefix:24})
    const start=numberOf(svc.from),end=numberOf(svc.to)
    function free(n){return n>=range.first&&n<=range.last&&(!pool||n<start||n>end)&&n!==numberOf(svc.gateway)}
    const candidates=[numberOf(nic.ip),range.start+5,range.first,range.first+1,range.last,range.last-1]
    let value=candidates.find(free)
    if(value===undefined)value=range.first
    return {ip:dotted(value),prefix:range.prefix}
}
function addresses(server){
    return String(server?.services?.zone||"").toLowerCase().split("\n").map(row=>{
        const parts=row.trim().split(/\s+/)
        if(parts.length===2)parts.unshift("a")
        return parts
    }).filter(row=>row[0]==="a"&&numberOf(row[1])<0&&numberOf(row[2])>=0)
}
function siteFor(code,info,client,devices){
    const server=code===33?6:code===44?7:2
    const fallback=code===33?"portal.test":code===44?"room.test":code===22?"pool.local":"lab.local"
    const ip=info(server)?.ip,dns=first(info,client).dns
    const resolver=(devices||[]).find(n=>n.type==="server"&&n.ip&&n.ip===dns)
    const records=addresses(info(resolver?.id||(code===44?6:server))).filter(l=>l[2]===ip)
    return (records.find(l=>l[1]===fallback)||records[0])?.[1]||fallback
}
function sharedFile(info){
    const files=(info(2).files||[]).filter(f=>f.size>0)
    const copies=info(1).files||[]
    return (files.find(f=>copies.some(c=>c.name===f.name&&c.size===f.size))||
        files.find(f=>f.name==="plan.txt")||files[0])?.name||"plan.txt"
}
function publication(info,links){
    let mapping=(info(3)?.nat?.rules||[]).find(r=>r.mode==="tcp"&&r.internal===80&&r.local===info(1)?.ip)
    return mapping?mapping.global+":"+mapping.external:(byCable(info,links,3,2)?.ip||"198.51.100.1")+":8080"
}
function webAddress(code,s,info,devices,links){
    if(code===35)return publication(info,links)
    if(code===36)return byCable(info,links,3,s.id)?.ip||s.options.url
    if(numberOf(s.options.url)>=0)return info(2)?.ip||s.options.url
    return siteFor(code,info,s.id,devices)
}
function selectedPair(devices,links,sim){
    const hosts=devices.filter(d=>d.type==="pc"||d.type==="laptop")
    const switches=devices.filter(d=>d.type==="switch")
    const connected=sw=>hosts.filter(h=>wire(links,h.id,sw.id))
    switches.sort((a,b)=>connected(b).length-connected(a).length||a.id-b.id)
    let sw=switches[0],pair=sw?connected(sw):[]
    // Prefer a working pair over two arbitrary IDs, even when other PCs
    // were placed first. Resolve the same actors throughout the walkthrough.
    if(sim){
        for(const candidate of switches){
            const seen={}
            for(const node of connected(candidate)){
                if(!node.ip||node.power===false||wire(links,node.id,candidate.id)?.cut)continue
                const port=sim.info(node.id).ports?.[0],net=bounds(port)?.network
                if(!net)continue
                if(seen[net]&&seen[net].ip!==port.ip)return [null,seen[net],node,candidate]
                seen[net]=node
            }
        }
    }
    pair=pair.concat(hosts.filter(h=>!pair.includes(h)))
    return [null,pair[0],pair[1],sw]
}
function actorsFor(step,devices,links,sim){
    let o=step.options||{}
    if(!o.actor)return step
    const actors=selectedPair(devices,links,sim)
    let src=actors[o.actor],peer=actors[o.peer]
    let missing=!src?"Сначала добавьте два компьютера на схему.":o.peer&&!peer?"Сначала разместите коммутатор.":""
    return Object.assign({},step,{id:src?.id||0,extra:peer?.id||"",missing:missing,other:actors[3-o.actor]?.id||0})
}
function propose(s,code,info,sim,devices,links){
    let o=s.options,mode=o.check||"",base=o.form
    if(!base)return null
    let form=Object.assign({},base),node=info(s.id)
    if(mode==="pool")return poolExample(node,form)
    if(mode==="wifi"){
        let ap=info(code===13?3:4).radio
        if(ap?.enabled&&ap.secure)return {ssid:ap.ssid,key:ap.key,auth:ap.auth}
        return null
    }
    if(mode==="record"){
        form.name=siteFor(code,info,1,devices);form.address=node.ip||form.address
    }else if(mode==="dns"){
        form.dns=info(2).ip||form.dns
    }else if(mode==="gateway"){
        form.gateway=byCable(info,links,3,1)?.ip||form.gateway
    }else if(mode==="vlan"){
        const partner=byCable(info,links,3,3-o.toward)
        let mine=byCable(info,links,3,o.toward)
        form.vlan=partner?.vlan>1?partner.vlan:mine?.vlan>1?mine.vlan:base.vlan
    }else if(mode==="interface"){
        const client=first(info,o.toward)
        if(client.gateway&&client.ip){form.ip=client.gateway;form.prefix=client.prefix}
        else if(client.ip){
            form.prefix=client.prefix
            form.ip=freeIn(bounds(client),occupied(devices,sim,s.id),"",base.ip)
        }
    }else if(s.action==="routes"&&base.network){
        let dest=first(info,s.id===3?2:1),range=bounds(dest)
        if(range){form.network=dotted(range.start);form.prefix=range.prefix}
        form.hop=byCable(info,links,7-s.id,s.id)?.ip||base.hop
    }else if(["pair","free","office","studio"].includes(mode)||code===36){
        let peer=first(info,s.other||3-s.id),own=first(info,s.id)
        const used=occupied(devices,sim,s.id)
        if(mode==="office"||mode==="studio"){
            const gateway=mode==="office"?byCable(info,links,2,1):byCable(info,links,5,3)
            if(gateway?.ip){
                form.gateway=gateway.ip
                form.prefix=mode==="office"?27:gateway.prefix
            }
            if(mode==="studio")form.dns=info(6).ip||form.dns
            const range=bounds({ip:form.gateway,prefix:form.prefix})
            form.ip=freeIn(range,used,own.ip,base.ip)
        }else{
            if(code===36){
                peer=first(info,2);own=byCable(info,links,3,2)||{}
                for(let port of node.ports||[])if(port.ip&&port.name!==s.extra)used[port.ip]=true
            }
            const range=bounds(peer)||bounds(own)||bounds(form)
            form.prefix=range.prefix
            form.ip=freeIn(range,used,own.ip,base.ip)
        }
    }
    if(base.ip&&!form.ip)return null
    return form
}
function formTip(s,code){
    const o=s.options,f=o.form
    if(!f)return ""
    if(o.check==="wifi"){
        const key=f.auth==="owe"?"Без пароля, с защитой OWE.":"Ключ для подключения указан в настройках точки."
        return "Выберите сеть «"+f.ssid+"». "+(f.key==="campus-lab"?"Попробуйте учебный ключ campus-lab.":key)
    }
    if(o.check==="pool")return "Попробуйте выдать адреса от "+f.from+" до "+f.to+". Префикс "+f.prefix+". Включите DHCP и нажмите «Применить»."
    if(f.dhcp)return "Выберите «Автоматически (DHCP)» и нажмите «Запросить адрес». После подтверждения сервером ПК проверит адрес тремя пробами ARP. Обычно это занимает от 4 до 7 с."
    if(f.http)return "Попробуйте включить «Сайт HTTP» и нажать «Применить». Текст на странице можно изменить."
    if(f.name)return "Включите ответы DNS. Пример строки для поля записей\nA "+f.name+" "+f.address+"\nМожно выбрать другое имя. Нажмите «Применить»."
    if(f.vlan)return "На "+s.extra+" выберите Access. Попробуйте VLAN "+f.vlan+". Для связи обоим портам нужен один номер."
    if(f.network)return "Попробуйте сеть "+f.network+", префикс "+f.prefix+" и следующий узел "+f.hop+". Нажмите «Добавить маршрут»."
    if(o.check==="interface")return "Включите "+s.extra+". Попробуйте адрес "+f.ip+" и префикс "+f.prefix+". Этот адрес должен быть шлюзом для ПК"+o.toward+"."
    let fields=[]
    if(f.ip)fields.push("адрес "+f.ip,"префикс "+f.prefix)
    if(f.gateway)fields.push("шлюз "+f.gateway)
    if(f.dns)fields.push("DNS "+f.dns)
    if(!fields.length)return ""
    let detail=""
    if([2,25,32,36].includes(code)){
        const range=bounds(f)
        if(range&&range.prefix!==24&&range.prefix<32)
            detail=" С таким префиксом адреса от "+dotted(range.first)+" до "+dotted(range.last)+" в одной подсети."
        detail+=" Шлюз для прямой связи не нужен."
    }
    return "Попробуйте указать "+fields.join(", ")+". Нажмите «Применить»."+detail
}
function resolve(step,devices,links,sim,code){
    let s=actorsFor(step,devices,links,sim)
    if(!sim||!code||!s.action)return s
    // Work on a copy: templates are shared by all visits to the lesson.
    const cache={}
    function info(id){return cache[id]||(cache[id]=sim.info(id)||{})}
    let o=Object.assign({},s.options)
    s=Object.assign({},s,{options:o})
    if(o.toward&&s.extra){
        const port=byCable(info,links,s.id,o.toward)?.name
        if(port&&port!==s.extra){
            for(const key of ["button","example","tip"])s[key]=String(s[key]||"").split(s.extra).join(port)
            s.extra=port
        }
    }
    if(o.form){
        o.form=propose(s,code,info,sim,devices,links)
        s.example=formTip(s,code)||(o.check==="wifi"?"Включите защиту на точке доступа. Затем выберите на ноутбуке эту сеть.":
            "В этой подсети мало свободных адресов. Попробуйте уменьшить префикс и проверьте настройки соседнего устройства.")
    }
    if(code===19){
        const address=info(2).ip,filename=sharedFile(info)
        for(const key of ["example","tip"]){
            let text=s[key]||""
            if(address)text=text.split("10.3.0.20").join(address)
            s[key]=text.split("plan.txt").join(filename)
        }
        if(s.action==="tools"&&o.extra&&address)o.extra=address+(o.part==="tftp"?" "+filename:"")
        if(s.action==="cli"&&o.command?.startsWith("type "))o.command="type "+filename
    }
    if(s.action==="cli"&&o.command){
        let cmd=o.command.split(" ")[0]
        if(cmd==="nslookup")o.command="nslookup "+siteFor(code,info,s.id,devices)
        if(cmd==="ping"||cmd==="tracert"){
            const dest=code===30?byCable(info,links,2,1)?.ip:info(2).ip
            if(dest)o.command=cmd+" "+dest
        }
        s.example="Попробуйте команду «"+o.command+"». В терминале нажмите Enter. Перед запуском команду можно изменить."
    }
    if(s.action==="web"&&o.url){
        o.url=webAddress(code,s,info,devices,links)
        s.example="Попробуйте открыть «"+o.url+"» в браузере устройства. Нажмите стрелку рядом с адресом или Enter."
    }
    if(code===33&&s.action==="config"&&s.id===5)
        s.example="Проследите кабель от SW3 к R5. Посмотрите адрес порта "+s.extra+". Для компьютеров это адрес шлюза."
    if(code===27&&s.action==="config"&&s.id===3)
        s.example="Откройте "+s.extra+" на R3. Запишите адрес порта со стороны ПК1, он понадобится для поля «Основной шлюз»."
    if(code===35&&s.action==="rule"){
        s.example="Направьте TCP с "+publication(info,links)+" на "+(info(1).ip||"адрес сервера")+", порт 80. Вместо предложенного внешнего порта можно выбрать другой."
    }
    if(code===40&&s.id===1&&s.action==="config")
        s.example="В IPv4 нажмите «Запросить адрес». В терминале можно выполнить ipconfig /release и затем ipconfig /renew. Сравните адрес сервера с адресом основного сервера на схеме."
    if(code===44&&s.action==="config"&&info(s.id).name)
        s.example="Запомните IPv4 устройства «"+info(s.id).name+"». При настройке DHCP добавьте его в исключения."
    // Stored command sequences remain available as one illustrative setup.
    if(!o.form&&s.example&&/\d+\.\d+\.\d+\.|[GF][ia]\d\/\d|(?:VLAN|группу|AS|область|процесс) \d/i.test(s.example)&&!["web","cli"].includes(s.action))
        s.example="Пример настройки. "+s.example
    return s
}
function message(ok,text){return {ok:ok,text:text}}
function good(text){return message(true,text)}
function attention(text){return message(false,text)}
// Compare the active server interface with the actual pool, not with a
// particular example. The "fix" action proposes a compatible address only.
function lessonServer(server){
    if(server?.type!=="server")return attention("Верните сервер на схему с помощью Ctrl+Z.")
    if(!server.power)return attention("Включите питание устройства «"+server.name+"».")
    const svc=server.services||{},nic=poolNic(server)
    if(!nic.name)return attention("Проверьте сетевую карту сервера.")
    const range=bounds(nic),pool=svc.dhcp?bounds({ip:svc.from,prefix:svc.prefix}):null
    if(!range||nic.dhcp||pool&&pool.network!==range.network){
        const reason=!nic.ip?server.name+" не может ответить без собственного IPv4.":
                     nic.dhcp?server.name+" сам запрашивает адрес у DHCP.":
                     "У сервера "+nic.ip+"/"+nic.prefix+", а пул в сети "+pool.network+". Здесь нет маршрутизатора. Измените адрес сервера или диапазон выдачи."
        return {ok:false,text:reason,button:"Настроить IPv4 сервера",serverPort:nic.name}
    }
    if(!svc.dhcp)return attention("Включите выдачу адресов по DHCP на "+server.name+" и нажмите «Применить».")
    if(!pool||!validIn(pool,svc.from)||!validIn(pool,svc.to))return attention("Выберите оба края пула внутри сети "+range.network+".")
    const start=numberOf(svc.from),end=numberOf(svc.to)
    let available=end-start+1
    for(const n of [nic.ip,svc.gateway].filter((v,i,a)=>v&&a.indexOf(v)===i))
        if(start<=numberOf(n)&&numberOf(n)<=end)--available
    if(available<2)return attention("Нужно хотя бы два свободных адреса сверх адреса сервера. Расширьте пул или выберите более крупную подсеть.")
    return null
}
function pairStatus(port,peer){
    if(!peer?.ip)return null
    if(!neighbors(port,peer)){
        const a=bounds(port),b=bounds(peer)
        if(a&&b&&a.network!==b.network)
            return attention("Получились разные сети — "+a.network+" и "+b.network+". Согласуйте префиксы и выберите два адреса внутри одной подсети.")
        return attention("Выберите два разных адреса узлов в одной подсети.")
    }
    return null
}
function gatewayStatus(port,router){
    if(!router?.ip)return attention("Сначала дайте порту маршрутизатора адрес в сети компьютера.")
    if(!router.up)return attention("Включите на маршрутизаторе порт "+router.name+".")
    if(!neighbors(port,router))return attention("Шлюз и компьютер должны иметь разные адреса в одной подсети. Сравните их префиксы.")
    return port.gateway===router.ip?null:attention("Сверьте поле «Основной шлюз» с адресом порта "+router.name+" со стороны компьютера.")
}
function waveMetric(v){
    return Number.isFinite(v)?v.toFixed(1).replace(".",","):"—"
}
function waveLine(code,m){
    if(!m?.id)return "Проверьте питание и радиомодули."
    if(!m.intact)return "Верните исходные стены, этаж и место ноутбука. Включите расчёт волн на точке."
    const level=waveMetric(m.level)+" дБм"
    switch(code){
    case 45:return "Потери  "+waveMetric(m.loss)+" дБ   ·   Приём  "+level
    case 46:return "Путь  "+waveMetric(m.metres)+" м   ·   Эхо  "+m.echoes.length
    case 47:return "Волна  "+waveMetric(m.wavelength)+" см   ·   PHY  "+m.phy+" Мбит/с"
    case 48:return "AP"+m.id+" → Ноутбук"+m.station+"   ·   SINR  "+waveMetric(m.sinr)+" дБ"
    case 49:return "Запас ответа  "+waveMetric(m.upMargin)+" дБ"
    case 50:return "Прямой  "+waveMetric(m.direct)+" дБм   ·   Эхо  "+(m.strongest<=-300?"нет":waveMetric(m.strongest)+" дБм")
    default:return level
    }
}
function waveStatus(s,id,sim,attempted,survey){
    const field=survey||sim.waveSurvey(1.5,false)
    const row=s.options.row
    const rule=sim.lesson.rules?.[row]
    if(!rule||rule.type!=="wave")return null
    const m=field?.meters?.[rule.id===4?1:0]
    if(!m?.intact)return attention(waveLine(id,m))
    if(field.checks[row]){
        if(id===46)return good(["Импульс выпущен. Сравните приход прямой волны и эха.",
            "Путь с отражением найден. Сравните задержки копий.",
            "Нижний срез отмечен. Запомните уровень приёма.","Верхний срез отмечен. Сравните его с нижним."][row])
        return good(({passage:"Прямой луч проходит без потерь в стенах.",
            level:"Уровень достаточен, ноутбук подключён.",
            short:"Теперь длина волны не превышает 6 см.",fast:"Радиолиния поддерживает требуемый режим.",
            sinr:"На этом месте сигнал достаточно сильнее помех.",
            budget:"Обе мощности в пределах задания.",reply:"Запаса хватает для ответа.",
            shadow:"Экран по-прежнему пересекает прямой луч.",bounce:"До ноутбука дошло достаточно сильное отражение."})[rule.value]||"Условие выполнено.")
    }
    if(!attempted)return null
    if(id===48&&!field.loadOk)return attention("Верните нагрузку AP3 от 20 % и AP4 от 55 %. Проверьте питание обеих точек и места ноутбуков.")
    if(id===46&&sim.lesson.inspected?.includes(row)&&!m.linked)
        return attention("Наблюдение записано. Проверьте связь ноутбука с AP3.")
    if(id===46&&rule.value==="paths"&&!m.reflections)
        return attention("Включите отражения в настройках Wi-Fi точки доступа.")
    return attention(s.tip)
}
function status(s,id,sim,attempted,pingId,survey){
    let options=s.options||{},mode=options.check||""
    if(s.missing)return attention(s.missing)
    if(mode==="wave")return waveStatus(s,id,sim,attempted,survey)
    if(s.action==="place"){
        let n=sim.devices.filter(x=>x.type===s.extra||s.extra==="pc"&&x.type==="laptop").length
        if(n>=options.count)return good(s.extra==="pc"?"Компьютеров на схеме — "+n+".":"Коммутатор на месте.")
        return null
    }
    if(!s.id)return null
    let node=sim.info(s.id),dest=s.action==="ping"||s.action==="cable"?sim.info(Number(s.extra)):null
    if(!node.type||dest&&!dest.type)return attention("Не хватает устройства. Попробуйте отменить удаление клавишами Ctrl+Z.")
    if(s.action==="cable"){
        let edge=wire(sim.links,s.id,Number(s.extra))
        if(!edge)return null
        if(edge.cut||!node.power||!dest.power)return attention("Кабель есть, но линия не работает. Проверьте питание и обе точки.")
        return good("Соединены "+node.name+" и "+dest.name+".")
    }
    if(mode==="power")return node.power?good(node.name+" включён. Можно проверить связь."):null
    if(!node.power)return attention("Включите "+node.name+" кнопкой питания около имени устройства.")
    if(s.action==="ping"){
        if(!node.ip||!dest.ip)return attention("Сначала нужен адрес у обоих устройств. Проверьте подписи под ними.")
        if(!attempted||pingId<0)return null
        let p=sim.probeStatus()
        if(p.family===6||p.ident!==pingId||p.source!==s.id||p.target!==Number(s.extra))return null
        if(p.received>0){
            if(options.expectLoss)return attention(id===4?"Ответ пришёл. Сравните номера VLAN. Возможно, оба порта уже в одной группе.":"Получен ответ. Проверьте адрес отправителя, направление и порядок правил ACL.")
            return good(dest.name+" ответил. Связь есть в обе стороны.")
        }
        if(p.running)return {text:"Запрос отправлен. Ждём ответа от "+dest.name+"…",waiting:true}
        if(options.expectLoss)return good(id===4?"Ответа нет. Этого мы и ожидали. Теперь задайте обоим портам общую VLAN.":"Ответа нет. Это ожидаемо. Проверьте и разрешённый запрос.")
        return attention("Ответ не пришёл. Посмотрите пример у лампочки или проверьте соединение на схеме.")
    }
    if(!mode)return null
    let ports=node.ports||[],port=ports.find(p=>p.name===s.extra)||ports[0]||{}
    let svc=node.services||{}
    if(id===43&&mode==="reserve"){
        const route=sim.routingInfo(s.id,"eigrp",true)
        const subnet=bounds(sim.info(2)?.ports?.[0])?.network
        if(!subnet)return attention("Проверьте IPv4 и маску на сервере.")
        if(!sim.running&&!(route.neighbors||[]).length)return attention("Включите ход времени, чтобы роутеры обменялись маршрутами.")
        const item=(route.alternatives||[]).find(row=>row.prefix===subnet)
        if(!item||item.active)return {waiting:true,text:"Пока нет готового пути к "+subnet+". Проверьте соседей EIGRP."}
        const spare=(item.paths||[]).find(p=>p.spare)
        if(spare)return good("Есть резерв через "+spare.ip+". RD "+spare.rd+" меньше FD "+item.fd+". Проверьте переключение.")
        if((route.neighbors||[]).filter(n=>n.state==="Up").length<2)
            return attention("Для резерва нужен второй сосед. Сверьте AS и активные порты на обоих концах линии.")
        return attention("Нет готового резерва к "+subnet+". Проверьте скорость линий и метрики. RD другого соседа должна быть меньше "+item.fd+".")
    }
    if(id===29&&mode==="pool"){
        const issue=lessonServer(node)
        if(issue&&!svc.dhcp&&!issue.button&&!attempted)return null
        return issue||good("Сервер готов выдавать адреса. Проверьте оба ПК.")
    }
    if(id===29&&mode==="lease"){
        const issue=lessonServer(sim.info(3))
        if(issue){
            if(!issue.button)issue.button="К настройке DHCP"
            return issue
        }
        if(!port.used)return attention("Подключите "+node.name+" к коммутатору.")
        if(!port.dhcp)return attention("Выберите «Автоматически (DHCP)» и нажмите «Запросить адрес».")
    }
    const info=n=>sim.info(n)||{}
    if(mode==="lease"){
        if(port.dhcp&&port.bound&&port.ip){
            const server=poolNic(info(id===29?3:2))
            if(server.ip&&port.dhcpServer!==server.ip)
                return attention("Адрес выдал другой сервер. Проверьте источник ответа и запросите аренду заново.")
            if(id===29){
                let pool=info(3).services||{}
                if(!neighbors(port,server)||numberOf(port.ip)<numberOf(pool.from)||numberOf(port.ip)>numberOf(pool.to))
                    return attention("Аренда осталась от прежнего пула. Запросите адрес заново.")
            }
            return good(node.name+" получил "+port.ip+".")
        }
        if(port.dhcp){
            if(!sim.running)return attention("Сеть на паузе. Включите реальное время, чтобы продолжить обмен.")
            if(port.dhcpStage===0)return attention("Нажмите «Запросить адрес», чтобы начать обмен.")
            const text=port.dhcpStage===3?"Сервер предложил "+port.offered+". Компьютер проверяет через ARP, свободен ли адрес. Обычно это занимает от 4 до 7 с.":
                       port.dhcpStage===2?"Сервер предложил адрес. Ждём подтверждения.":
                       port.dhcpStage===7?"Адрес занят. Компьютер повторит запрос.":node.name+" ищет DHCP-сервер. Ждём ответа."
            return {text:text,waiting:true}
        }
        return null
    }
    if(mode==="wifi"){
        let setup=node.radio||{},ap=info(id===33?4:3)
        if(!ap.radio?.secure)return attention("Включите защиту на точке доступа.")
        if(setup.secure&&setup.ap===ap.id&&setup.state==="Подключено")return good("Есть защищённое подключение к "+setup.ssid+".")
        if(attempted&&setup.enabled&&setup.ssid!==ap.radio.ssid)return attention("Выберите сеть точки "+ap.name+" и проверьте ключ.")
        if(setup.enabled&&setup.joining)return {waiting:true,text:"Проверяем подключение…"}
        if(attempted&&setup.enabled&&setup.state)return attention(setup.state+". Проверьте имя сети и ключ.")
        return null
    }
    if(mode==="web"||mode==="badDns"){
        let result=sim.webStatus(s.id)
        const requested=String(result.url||"").replace(/^https?:\/\//i,"").split("/")[0].toLowerCase().replace(/:80$/,"")
        const byName=numberOf(options.url)<0&&!options.url.includes(":")
        let same=requested===String(options.url).toLowerCase().replace(/:80$/,"")
        if(!same&&byName){
            const server=info(id===33?6:id===44?7:2),resolver=id===44?info(6):server
            same=addresses(resolver).some(row=>row[1]===requested&&row[2]===server.ip)
        }
        if(!result.url||!same)return null
        if(result.state==="wait")return {text:"Запрос отправлен. Ждём ответа.",waiting:true}
        if(result.state==="ok"&&String(result.status)==="304"&&result.cached)
            return good("Сайт ответил кодом 304. Страница не менялась, браузер открыл сохранённую копию.")
        if(result.state==="ok"&&String(result.status)==="200")return good(mode==="badDns"?"Имя уже работает. Можно переходить к проверке.":"Страница получена. Сервер ответил кодом 200.")
        if(result.state==="error")return mode==="badDns"&&!result.target?good("Имя не найдено. Проверьте у ПК1 адрес DNS."):attention("Страница не открылась. Убедитесь, что имя указывает на адрес сайта и служба HTTP включена.")
        return null
    }
    if(mode==="record"){
        if(!svc.dnsOn)return attempted?attention("Включите «Отвечать на запросы DNS» и примените настройки."):null
        const hit=addresses(node).find(row=>row[2]===node.ip)
        if(hit)return good("Имя "+hit[1]+" указывает на "+node.ip+".")
        return attempted?attention("Добавьте запись A с выбранным именем и адресом этого сервера."):null
    }
    if(mode==="http")return svc.http?good("Служба HTTP включена. Откройте страницу на ПК1."):null
    if(mode==="vlan"){
        const partner=byCable(info,sim.links,s.id,3-options.toward)
        if(!port.used)return attention("Подключите компьютер к коммутатору.")
        if(port.up&&!port.trunk&&port.vlan>1){
            if(options.toward===2&&partner?.vlan!==port.vlan)return attention("Порты в разных VLAN. Сравните номера обеих групп.")
            return good(port.name+" в VLAN "+port.vlan+".")
        }
        return attempted?attention("Проверьте на "+s.extra+" режим Access и выберите отдельную VLAN."):null
    }
    if(mode==="interface"){
        if(!port.up)return attempted?attention("На "+port.name+" поставьте галочку «Включён»."):null
        const other=first(info,options.toward)
        const issue=gatewayStatus(other,port)
        if(issue)return attempted?issue:null
        if(options.toward===2&&bounds(other)?.network===bounds(first(info,1))?.network)
            return attention("Для маршрутизации нужны две разные подсети.")
        return good(port.name+" включён. Адрес "+port.ip+" совпадает со шлюзом.")
    }
    if(mode==="dns"){
        const resolver=sim.devices.find(n=>n.type==="server"&&n.ip&&n.ip===port.dns)
        if(resolver&&info(resolver.id).services?.dnsOn&&addresses(info(resolver.id)).some(row=>row[2]===info(2).ip))
            return good("DNS настроен. Повторите запрос.")
        return attempted?attention("Укажите в поле DNS адрес сервера, на котором есть запись для сайта."):null
    }
    if(!port.ip)return attempted?attention("Поле IPv4 пока пустое. Введите адрес и нажмите «Применить»."):null
    if(occupied(sim.devices,sim,s.id)[port.ip])return attention("Адрес "+port.ip+" уже занят. Выберите другой адрес в той же подсети.")
    if(!validIn(bounds(port),port.ip))return attention("Это служебный адрес. Выберите свободный номер между первым и последним адресами сети.")
    if(mode==="pair"||mode==="free"){
        const peer=first(info,s.other||3-s.id)
        let issue=pairStatus(port,peer)
        if(issue)return issue
    }
    if(mode==="office"&&port.prefix!==27)return attention("Проверьте размер сети. Нужен самый маленький блок для 24 ПК и одного шлюза.")
    if(mode==="office"||mode==="gateway"||mode==="studio"){
        const gateway=mode==="studio"?byCable(info,sim.links,5,3):byCable(info,sim.links,mode==="gateway"?3:2,1)
        let issue=gatewayStatus(port,gateway)
        if(issue)return attempted||port.gateway?issue:null
        if(mode==="studio"&&!port.dns)return attention("Укажите DNS-сервер для поиска сайта по имени.")
    }
    return good("Сохранён адрес "+port.ip+"/"+port.prefix+".")
}

// Pick a useful first correction. Do not prescribe a saved solution when
// the student already has an alternative working pair of addresses.
function recovery(code,steps,sim,rule){
    if(!rule||!steps?.length)return null
    if(rule.type==="wave"){
        const row=sim.lesson.rules.findIndex(r=>r.type==="wave"&&r.id===rule.id&&r.value===rule.value)
        const index=steps.findIndex(s=>s.options?.check==="wave"&&s.options.row===row)
        if(index<0)return null
        const step=steps[index],field=sim.waveSurvey(1.5,false)
        const m=field.meters?.[rule.id===4?1:0]
        if(!m?.intact)return {index:index,text:waveLine(code,m)+" Если только что изменили схему, нажмите Ctrl+Z.",button:"К шагу",preview:true}
        if(code===48&&!field.loadOk)return {index:index,text:"На AP3 верните нагрузку от 20 %, на AP4 от 55 %. Сохраните оба рабочих места.",button:step.button}
        if(rule.value==="paths"&&!m.reflections)return {index:index,text:"Включите отражения в Wi-Fi точки AP3 и снова откройте «Пути».",button:"Wi-Fi точки AP3",action:"reflections"}
        return {index:index,text:step.body,button:step.button}
    }
    if(code===29){
        const issue=lessonServer(sim.info(3))
        if(issue?.serverPort)return {index:0,action:"serverIp",text:issue.text,button:issue.button}
    }
    if(code===26)return {index:0,action:"letter",text:"Откройте опыт и проследите путь до ответа на второй ping.",button:"Открыть опыт"}
    let found=null,firstPing=null
    for(let i=0;i<steps.length;i++){
        let step=resolve(steps[i],sim.devices,sim.links,sim,code),o=step.options||{}
        let kind=step.action
        if(step.missing)continue
        if(kind==="subnet"||kind==="cli"||kind==="table"||kind==="coverage")continue
        if(kind==="ping"){
            if(!o.expectLoss&&(firstPing===null||step.id===rule.id&&Number(step.extra)===Number(rule.value)))firstPing=i
            continue
        }
        let current=status(step,code,sim,true,-1)
        if(current?.ok)continue
        if(code===28&&kind==="web"&&!sim.lesson.inspected?.length)
            return {index:i,text:"Сначала откройте сайт Сервера2 по имени. Затем в шаге 2 проследите путь от имени до страницы.",button:step.button}
        if(kind==="web"||kind==="inspect"){
            if((rule.type==="inspect"||rule.type==="http")&&o.check!=="badDns"&&
               (kind==="inspect"||step.id===rule.id&&step.options.url===rule.value||code===28))
               found={index:i,text:step.body,button:step.button}
            continue
        }
        if(!o.check&&kind!=="cable"&&kind!=="place")continue
        // When comparing a pair of free addresses, let the student fix
        // the second address instead of repeatedly going back to the first.
        if((o.check==="free"&&o.actor===1||code===2&&step.id===1)&&current?.text?.includes("разные сети"))continue
        return {index:i,text:current?.text&&!current.waiting?current.text:step.body,button:step.button}
    }
    if(found)return found
    if(firstPing!==null)return {index:firstPing,text:steps[firstPing].tip||steps[firstPing].body,button:"К проверке связи",preview:true}
    return null
}

// Keep links, recovery and examples anchored to the same cables as the
// grader. Never change the canonical task (including teacher-owned text).
function ruleFor(raw,index,code,sim){
    if(!code||!raw)return raw
    const info=n=>sim.info(n)||{}, links=sim.links, devices=sim.devices
    const r=Object.assign({},raw),k=r.type,id=r.id
    function use(other){r.port=byCable(info,links,id,other)?.name||r.port}
    if(k==="vlan"||k==="interface")use(code===30?1:index+1)
    if(k==="relay"||k==="accessGuard")use(code===40?3:1)
    if(k==="dynamic")use(3)
    if(k==="trunk")use(4)
    if(k==="hsrp")use(5+index)
    if(k==="vlanGateway"){
        r.port=String(byCable(info,links,3,index)?.vlan||r.port)
        r.trunk=byCable(info,links,4,3)?.name
    }
    if(code===40)r.trusted=byCable(info,links,4,2)?.name
    if(code===36)r.second=byCable(info,links,3,2)?.name
    if(code===19&&k==="file")r.value="2 "+sharedFile(info)
    if(code===29)r.serverFix=!!lessonServer(info(3))?.serverPort
    if(k==="ip"||k==="inSubnet"){
        let port=first(info,id)
        if(!port.ip&&[2,25,29].includes(code))port=first(info,code===29?3:3-id)
        if(port.ip)r.value=port.ip+"/"+port.prefix
        if(code===2||code===25){
            const base={ip:(code===25?"192.168.7.":"192.168.1.")+(id*10),prefix:24}
            const s={id:id,options:{check:"pair",form:base}}
            s.options.form=propose(s,code,info,sim,devices,links)
            if(s.options.form)r.value=s.options.form.ip+"/"+s.options.form.prefix
            r.pairHint=formTip(s,code)||"В подсети соседа нет свободного адреса. Выберите для обоих ПК более короткий префикс."
        }
    }
    if(k==="dns")r.value=siteFor(code,info,id,devices)+" "+(info(code===33?6:2).ip||"")
    if(k==="http")r.value=webAddress(code,{id:id,options:{url:r.value}},info,devices,links)
    if(code===28&&k==="inspect")r.site=siteFor(code,info,1,devices)
    if(code===4&&k==="vlan")r.value=String([1,2].map(n=>byCable(info,links,3,n)?.vlan).find(v=>v>1)||20)
    if(code===5&&k==="interface"){
        const peer=first(info,index+1)
        if(peer.gateway)r.value=peer.gateway+"/"+peer.prefix
    }
    return r
}

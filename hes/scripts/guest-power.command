#!/bin/zsh -f
# Display one completed read-only SoCCP scan at a time. No writes or extra sensor queries.
emulate -L zsh
setopt NO_UNSET
export LC_NUMERIC=C
typeset -r pattern='"HESPowerSample" = "([0-9]{1,10}) ([0-9]{1,4}) (-?[0-9]{1,3}) (-?[0-9]{1,5}) ([0-9]{1,4}) (-?[0-9]{1,10}) (-?[0-9]{1,8}) (-?[0-9]{1,8})"'
typeset -i last=-1 same=0
show_power_sample() {
    local listing="$1"
    [[ $listing =~ $pattern ]] || return 1
    local -i ms=$match[1] flags=$match[2] pct=$match[3] left=$match[4] mv=$match[5] current=$match[6] uv=$match[7] ua=$match[8]
    (( ms<=4294967295 && flags<640 && (mv==0 || (mv>=2500 && mv<=5000)) )) || return 1
    if (( last==ms )); then
        (( ++same ))
        if (( same*5>=45 )); then return 1; fi
        return 0
    fi
    last=$ms
    same=0
    printf '\n开机后 %.1f 秒　' $(( ms/1000.0 ))
    if (( (flags&4) && !(flags&8) && pct>=0 && pct<=100 )); then
        printf '剩余 %d%%' $pct
        if (( left>=0 && left<=20000 )); then printf '（%d mAh）' $left; fi
    else
        printf '剩余电量暂不可用'
    fi
    if (( mv )); then printf '　电池 %.3f V' $(( mv/1000.0 )); fi
    printf '\n'
    if (( (flags&3)==3 )); then
        if (( uv>=3500000 && uv<=22000000 && ua>=0 && ua<=10000000 )); then
            printf 'USB 输入 %.3f W（%.3f V × %.3f A）\n' $(( uv*ua/1.0e12 )) $(( uv/1.0e6 )) $(( ua/1.0e6 ))
        else
            printf '已接电，输入功率暂不可用\n'
        fi
    elif (( flags&1 )); then
        printf 'USB 未供电\n'
    else
        printf '正在确认供电状态\n'
    fi
}
typeset -r fanpattern='"HESFanSample" = "([0-9]{1,10}) (-?[0-9]{1,4}) ([0-9]{1,5}) ([0-9]{1,3}) (-?[0-9]{1,5}) ([0-9]) ([0-9]{1,2}) (-?[0-9])"'
typeset -i lastfan=-1 lastfault=0 lastlight=0
typeset lastdetail=''
typeset -r routepattern='"HESFanRoute" = "([1-4]) ([0-9]{1,2}) ([0-9]{1,3}) ([0-9]{1,3}) ([0-4]) ([01])"'
show_fan_sample() {
    [[ $1 =~ $fanpattern ]] || return 1
    local -i sec=$match[1] temp=$match[2] target=$match[3] pwm=$match[4] rpm=$match[5] error=$match[6] kind=$match[7] light=$match[8]
    (( sec<=4294967295 && temp>=-1 && temp<=1250 && target<=13000 && pwm<=100 &&
       rpm>=-1 && rpm<=20000 && (kind==0 || kind==2 || kind==11 || kind==12 || kind==17) &&
       light>=-3 && light<=2 )) || return 1
    (( lastfan!=sec )) || return 0
    lastfan=$sec
    local detail=''
    if (( error==1 || error==2 )) && [[ $1 =~ $routepattern ]]; then
        local -a lines=('供电' 'PWM 引脚' '转速反馈' 'PWM 控制器')
        local -a stages=('总线配置' '访问表' '未找到通道' '通道归属' '通道重复' '通道变化' '只读映射' '命令映射' '身份读取' '型号不符' '型号变化')
        local -i line=$match[1] stage=$match[2] a=$match[3] b=$match[4] probes=$match[5] retry=$match[6]
        if (( stage<=11 && a<=255 && b<=255 )); then
            detail="$lines[$line]，${stages[$stage]:-状态检查}"
            if (( stage>=9 )); then detail+=" $(printf '%02x/%02x' $a $b)"; fi
            if (( retry )); then detail+="，等待复查（已查 $probes 次）"; fi
        fi
    fi
    if (( error && lastfault==error && lastlight==light )) && [[ $lastdetail == "$detail" ]]; then
        if (( temp>=0 && sec%30<5 )); then printf '芯片测点最高 %.1f °C\n' $(( temp/10.0 )); fi
        return 0
    fi
    lastfault=$error
    lastdetail=$detail
    lastlight=$light
    if (( temp>=0 )); then printf '芯片测点最高 %.1f °C　' $(( temp/10.0 )); fi
    if (( error )); then
        local -a reason=('芯片或引脚未确认' '已有控制器占用' '引脚设置失败' '调速失败' '缺少有效反馈' '转速过低' '转速超出范围' '温度读数过期' '无法确认输出关闭')
        printf '风扇自动调速暂停（%s）%s\n' "$reason[$error]" "$detail"
    elif (( !target )); then
        printf '未请求风扇散热\n'
    else
        printf '风扇目标 %d RPM，PWM %d%%' $target $pwm
        if (( rpm>=0 )); then printf '，最近实测 %d RPM\n' $rpm; else printf '，等待转速反馈\n'; fi
    fi
    if (( light<0 )); then printf '灯效供电尚未确认（%d）\n' $light; fi
}
typeset -r ratepattern='"HESPanelRate" = "([0-9]{1,3}) ([0-9]{1,10}) ([0-9]{1,10}) ([0-9]{1,3}) ([0-9]{1,10}) ([0-9]{1,3})"'
typeset -r flowpattern='"HESVideoFlow" = "([0-9]{1,10}( [0-9]{1,10}){6} -?[0-9]{1,10}( [0-9]{1,10}){6})"'
typeset lastRate='' lastFlow='' videoState=''
typeset -i lastSubmit=-1 lastFeed=-1 lastDecode=-1 lastDeliver=-1 lastFault=-1
show_video_delta() {
    # IORegistry reports totals for all clients. An idle VPU alone cannot
    # distinguish buffering, a paused player and a software decoder.
    local -i submit=$1 feed=$2 decode=$3 deliver=$4 fault=$5
    local state
    if (( lastSubmit<0 || submit<lastSubmit || feed<lastFeed || decode<lastDecode ||
          deliver<lastDeliver || fault<lastFault )); then
        state='正在采样，累计帧数仅供参考'
    elif (( decode>lastDecode )); then
        state="硬解有输出　新增 $((decode-lastDecode)) 帧　交回播放器 $((deliver-lastDeliver)) 帧"
    elif (( deliver>lastDeliver )); then
        state="正在交回已解码的帧　新增 $((deliver-lastDeliver)) 帧"
    elif (( fault>lastFault )); then
        state='硬解会话报错，等待恢复'
    elif (( feed>lastFeed )); then
        state='硬件已收到输入，暂未出帧'
    elif (( submit>lastSubmit )); then
        state='系统已提交，硬件暂未收到新帧'
    else
        state='未见新增硬解帧，无法据此判定软解'
    fi
    if [[ $state != $videoState ]] || (( decode>lastDecode || deliver>lastDeliver )); then
        printf '视频本次采样（全系统）　%s\n' "$state"
    fi
    videoState=$state
    lastSubmit=$submit lastFeed=$feed lastDecode=$decode lastDeliver=$deliver lastFault=$fault
}
show_panel_video() {
    local -a rates flow
    if [[ $1 =~ $ratepattern && $MATCH != $lastRate ]]; then
        lastRate=$MATCH
        rates=("${match[@]}")
        if (( !rates[6] )); then
            print '面板动态刷新尚未启用'
        elif (( !rates[1] )); then
            printf '面板启动档 %u Hz　等待确认首次动态切换\n' $rates[6]
        else
            printf '面板最近确认 %u Hz　切至 60 Hz %u 次　切至其他档 %u 次　恢复原档 %u 次\n' $rates[1] $rates[2] $rates[3] $rates[5]
        fi
    fi
    if [[ $1 =~ $flowpattern ]]; then
        local sample=$MATCH
        flow=(${=match[1]})
        if (( $#flow==14 && flow[14]==2 )); then
            show_video_delta $flow[1] $flow[2] $flow[3] $flow[4] $flow[10]
            [[ $sample != $lastFlow ]] || return 0
            lastFlow=$sample
            printf '视频累计　提交 %u　硬件输入 %u　硬解返回 %u　交回播放器 %u　丢弃 %u\n' $flow[1] $flow[2] $flow[3] $flow[4] $flow[5]
            if (( flow[6] || flow[9] || flow[10] || flow[12] )); then
                printf '视频错误　接口 %u（%u/%d）　帧 %u　会话 %u　固件 %u\n' $flow[6] $flow[7] $flow[8] $flow[9] $flow[10] $flow[12]
            fi
        else
            lastSubmit=-1
            if [[ $sample != $lastFlow ]]; then print '等待视频服务就绪'; fi
            lastFlow=$sample
        fi
    else
        lastSubmit=-1
        lastFlow=''
    fi
}
print '电量与功率　按 Control-C 退出'
print 'USB 输入包含充电和供电损耗，整机耗电量仍需独立测量。'
typeset waiting=''
while true; do
    listing="$(/usr/sbin/ioreg -r -k HESFanSample -d 1 -l -w 0 2>/dev/null)"
    if [[ -z $listing ]]; then listing="$(/usr/sbin/ioreg -r -k HESPowerSample -d 1 -l -w 0 2>/dev/null)"; fi
    if show_power_sample "$listing"; then
        waiting=''
    elif [[ -z $waiting ]]; then
        print '等待读数更新…'
        waiting=yes
    fi
    show_fan_sample "$listing"
    show_panel_video "$listing"
    /bin/sleep 5
done

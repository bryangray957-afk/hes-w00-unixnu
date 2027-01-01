#!/bin/zsh -f
# Read the driver's numeric snapshots, never open cu.BLTH or request power.
emulate -L zsh
setopt NO_UNSET
bt_fields() {
    local pattern="\"$1\" = \"(-?[0-9]{1,10}( [0-9]{1,10}){$2})\""
    [[ $3 =~ $pattern ]] || return 1
    reply=(${=match[1]})
}
bt_status() {
    local -a reply b h s a d c
    bt_fields HESBtBoot 14 "$1" || return 1
    b=("${reply[@]}")
    bt_fields HESBtHci 7 "$1" || return 1
    h=("${reply[@]}")
    bt_fields HESBtScan 8 "$1" || return 1
    s=("${reply[@]}")
    (( $#b==15 && $#h==8 && $#s==9 && b[1]>=-1 && b[1]<=3 && b[14]<=1 &&
       h[6]<=255 && h[5]<=65535 && s[7]<=255 && s[6]<=65535 )) || return 1
    local -a steps=('分配内存' '启动串口线程' '映射控制器' '无线供电' '复位拉低' '复位释放' '固件或身份应答' '串口注册' '切换波特率' '串口发送或等待应答' '等待固件文件')
    if bt_fields HESBtRecovery 5 "$1"; then
        if (( reply[1]==3 )); then print '上次传输已停止，等待系统重新打开蓝牙。'
        elif (( reply[1]==4 )); then print '控制器身份不匹配，已停止加载。'; fi
        if (( reply[2]>1 || reply[5] )); then
            printf '初始化 %u 次　自动重试 %u 次　恢复 %u 次　上次故障阶段 %u　传输中止 %u 次\n' $reply[2] $reply[3] $reply[4] $reply[5] $reply[6]
        fi
    fi
    if (( b[1]<0 )); then
        if (( b[2]>=1 && b[2]<=$#steps )); then
            printf '蓝牙启动失败，停在%s。' "$steps[$b[2]]"
        else
            printf '蓝牙启动失败，请检查启动文件。'
        fi
        printf '阶段 %d / %d，版本和地址应答 %d / %d\n' $b[2] $b[3] $b[4] $b[5]
    elif (( b[1]!=3 )); then
        printf '蓝牙控制器初始化中，阶段 %d。\n' $b[3]
    elif (( b[9]!=3 )); then
        print '控制器已启动，系统串口尚未就绪。'
    elif (( !b[7] )); then
        print '控制器已启动，尚未观察到系统蓝牙服务启动。'
    elif (( !b[14] )); then
        if (( b[12] )); then print '控制器已启动，蓝牙串口当前已关闭。'
        else print '控制器已启动，系统服务尚未接管串口。'; fi
    elif (( !h[1] )); then
        print '串口已打开，尚未发出蓝牙命令。'
    elif (( !h[2] )); then
        print '系统已发出命令，等待控制器应答。'
    elif (( s[1] && !s[8] && s[9] )); then
        print '只收到低功耗广播，经典蓝牙还没收到设备报告。重复广播会重复计数。'
    elif (( s[8] || s[9] )); then
        print '已收到发现报告。重复广播也计数，设备列表以系统设置为准。'
    elif (( s[5] && s[6]==8204 && s[7]==18 && !s[9] )); then
        print '芯片拒绝过低功耗扫描参数，目前没有低功耗设备报告。'
    elif (( !s[4] && s[5] )); then
        print '控制器拒绝过扫描请求。'
    elif (( !s[4] )); then
        print '控制器已应答，尚未观察到成功启动扫描。'
    else
        print '控制器已接受扫描，尚未收到设备报告。'
    fi
    printf '系统服务启动 %u / %u　打开 %u　关闭 %u　占用 %u　打开错误 %u　串口错误 %u\n' $b[7] $b[8] $b[12] $b[13] $b[10] $b[11] $b[15]
    printf 'HCI 命令 %u　应答 %u　复位 %u　最近命令 %04x　超时 %u\n' $h[1] $h[2] $h[3] $h[4] $h[7]
    printf '扫描请求　经典 %u　低功耗 %u / %u　已接受 %u　报告 %u / %u\n' $s[1] $s[2] $s[3] $s[4] $s[8] $s[9]
    if bt_fields HESBtDelivery 6 "$1"; then
        d=("${reply[@]}")
        if (( $#d==7 && d[2]<=d[1] && d[2]>=0 )); then
            printf '可连接广播 %u　其中声明可发现 %u　经典查询完成 %u　取消 %u\n' $d[1] $d[2] $d[3] $d[4]
            printf '低功耗事件入队 %u　拥塞丢弃 %u　系统已读串口 %u 字节\n' $d[5] $d[6] $d[7]
        fi
    fi
    if bt_fields HESBtClassic 12 "$1"; then
        c=("${reply[@]}")
        if (( $#c==13 && c[5]>=0 && c[5]<=3 && c[7]<=3 && c[8]<=15 && c[9]<=4 )); then
            printf '经典查询 %u　完成 %u　取消 %u　报告 %u　名称请求 %u　名称返回 %u\n' $c[1] $c[2] $c[3] $c[4] $c[10] $c[11]
            printf '查询范围 %u　时长 %u × 1.28 秒　模式 %u　事件格式 %u　过滤状态 %u　短报告 %u\n' $c[5] $c[6] $c[7] $c[8] $c[9] $c[12]
        fi
    fi
    local hardware='"HESBtHw" = "([0-9]{1,10})"'
    if bt_fields HESBtBoard 2 "$1" && (( reply[1] )); then
        printf '原厂配置 .b%02x　射频修订 %u 字节　下载应答 %u\n' $reply[1] $reply[2] $reply[3]
    fi
    if [[ $1 =~ $hardware ]]; then
        printf '系统服务读取实体蓝牙配置 %u 次。\n' "$match[1]"
    fi
    if bt_fields HESBtAddress 8 "$1"; then
        a=("${reply[@]}")
        if (( $#a==9 && a[1]>=0 && a[1]<=3 && a[5]<=a[4] && a[6]<=256 && a[9]<=16777215 )); then
            printf '低功耗扫描已启动 %u 次　系统地址已确认 %u 次　临时地址确认 %u / %u\n' $a[7] $a[3] $a[5] $a[4]
            if (( a[9] && a[9]!=((h[5]<<8)|h[6]) )); then printf '上次复位后最早的命令错误 %04x / %02x\n' $((a[9]>>8)) $((a[9]&255)); fi
        fi
    fi
    if (( h[5]==0xfd3c && h[6]==1 && s[4] && (s[8] || s[9]) )); then
        print '厂商命令 fd3c 未获支持，控制器已返回扫描报告。'
    elif (( h[6] )); then printf '最近命令错误 %04x / %02x\n' $h[5] $h[6]; fi
    if (( s[5] )); then printf '扫描错误 %04x / %02x\n' $s[6] $s[7]; fi
}
print '蓝牙状态　显示本次开机累计值，按 Control-C 退出'
typeset prior=''
while true; do
    listing="$(/usr/sbin/ioreg -r -k HESBtBoot -d 1 -l -w 0 2>/dev/null)"
    summary="$(bt_status "$listing" || print '等待蓝牙驱动报告…')"
    if [[ $summary != "$prior" ]]; then
        print
        print -r -- "$summary"
        prior=$summary
    fi
    /bin/sleep 3
done

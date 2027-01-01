#!/bin/zsh -f
# Run manually on the HES desktop. All payloads come from the immutable OS.
emulate -L zsh
setopt NO_UNSET
export LC_ALL=C
[[ $HOME == /Users/hes && $EUID == 501 ]] || exit 1
typeset -a assets counter
assets=(
    '/System/Library/PrivateFrameworks/MediaAnalysis.framework/Versions/A/Resources/mubb_md10.mlmodelc/aem-md10-video-encoder-p6bg4-q8b_conv1.rb0to7.head.bin'
    '/System/Library/PrivateFrameworks/MediaAnalysis.framework/Versions/A/Resources/mubb_md8.mlmodelc/aem-md8-video-encoder-pal-6bit-grp-4.bin'
    '/System/Library/PrivateFrameworks/EmbeddingCore.framework/Versions/A/Resources/SystemSearch/v8.0.0/md8-text-encoder.mlmodelc/aem-md8-lang-encoder-pal-6bit-grp-4.bin'
    '/System/Library/PrivateFrameworks/EmbeddingCore.framework/Versions/A/Resources/SystemSearch/v10.0.0/md10-text-encoder.mlmodelc/aem-md10-lang-encoder-pal-6bit-grp-4.bin'
    '/System/iOSSupport/System/Library/PrivateFrameworks/HomeUI.framework/Versions/A/Resources/Assets.car'
    '/System/Library/CoreImage/CIInpainting.cifilter/Contents/Resources/inp_gen_eds2_00_q16.espresso.weights'
    '/System/Library/CoreImage/CIInpainting.cifilter/Contents/Resources/inp_fcs_eds2_00_q16_s30.espresso.weights'
    '/System/Library/LinguisticData/RequiredAssets_zh-Hans.bundle/AssetData/Chinese.lm/lm.dat'
    '/System/Library/PrivateFrameworks/VisualLookUp.framework/Versions/A/Resources/assets_582/NatureworldV2Model/weights/weight.bin'
    '/System/Library/PrivateFrameworks/VisualLookUp.framework/Versions/A/Resources/assets_581/Argos2DV2Model/weights/weight.bin'
    '/System/Library/LinguisticData/RequiredAssets_zh-Hant.bundle/AssetData/Chinese.lm/lm.dat'
    '/System/Library/LinguisticData/RequiredAssets_yue-Hant.bundle/AssetData/Chinese.lm/lm.dat'
)
typeset -r pattern='"HESReadMeter" = "MARK UFSMETER t=([0-9]{1,18}) hz=([0-9]{1,9}) p=([0-9]{1,10}) d=([0-9]{1,10}) err=0"'
typeset -i have_clock=0
zmodload zsh/datetime 2>/dev/null && have_clock=1
typeset summary=''

sample_ufs() {
    local listing
    listing=$(/usr/sbin/ioreg -r -c HesWindow -d 1 -l -w 0) || return 1
    [[ $listing =~ $pattern ]] || return 1
    counter=("$match[@]")
    (( counter[1] > 0 && counter[2] > 0 && counter[3] <= 4294967295 && counter[4] <= 4294967295 ))
}
read_asset() {
    local result
    result=$(/bin/dd if="$1" of=/dev/null bs=1m count="$2" 2>&1) || return 1
    [[ $result == *$'\n'"$(( $2 * 1048576 )) bytes transferred in "* ]]
}
measure_set() {
    local -i first=$1 count=$2 blocks=$3 pass i worker failed
    local -a jobs_to_wait start
    local -F 9 begin end elapsed seconds disk_mb total_mb coverage
    local label note row
    total_mb=$(( 1.048576 * count * blocks ))
    for (( i=first; i<first+count; ++i )); do
        if [[ ! -r $assets[i] || ! -f $assets[i] || -L $assets[i] ]]; then
            print "找不到本组系统文件，跳过 $count 路测试。"
            return 0
        fi
    done
    for pass in 1 2; do
        label=首读
        (( pass == 2 )) && label=重读
        print "开始 $count 路$label，每个文件读取 $blocks MiB。"
        jobs_to_wait=()
        failed=0
        sample_ufs || return 1
        start=("$counter[@]")
        begin=${EPOCHREALTIME:-0}
        for (( i=first; i<first+count; ++i )); do
            read_asset "$assets[i]" "$blocks" &
            jobs_to_wait+=($!)
        done
        for worker in "$jobs_to_wait[@]"; do
            wait "$worker" || failed=1
        done
        end=${EPOCHREALTIME:-0}
        (( !failed )) || return 1
        sample_ufs || return 1
        (( counter[1] > start[1] && counter[2] == start[2] && counter[3] >= start[3] && counter[4] >= start[4] )) || return 1
        seconds=$(( (counter[1]-start[1]) * 1.0 / start[2] ))
        elapsed=$(( end - begin ))
        (( have_clock && elapsed > 0 && elapsed <= seconds )) || elapsed=$seconds
        disk_mb=$(( (counter[3]-start[3]) * 0.004096 ))
        coverage=$(( disk_mb / total_mb ))
        note=''
        if (( coverage < 0.8 )); then note='（设备读量偏少，可能命中缓存）'
        elif (( coverage > 1.2 )); then note='（含额外读取）'
        fi
        printf -v row '%d 路%s　文件 %.0f　UFS %.0f MB/s%s' \
            "$count" "$label" "$(( total_mb / elapsed ))" "$(( disk_mb / seconds ))" "$note"
        print -r -- "$row"
        printf '  文件 %.1f MB / %.3f 秒，设备 %.1f MB / %.3f 秒\n' "$total_mb" "$elapsed" "$disk_mb" "$seconds"
        summary+="$row"$'\n'
    done
}
print '仅顺序读取系统文件。UFS 列含后台活动和预读，计时覆盖两次驱动采样之间的时间。'
sample_ufs || { print '未读到有效的 HES 设备计数，已停止。'; exit 1; }
measure_set 1 1 64 && measure_set 2 4 48 && measure_set 6 7 40 || {
    print '文件未读完，或设备计数不连续。已停止。'
    exit 1
}
[[ -n $summary ]] || exit 1
/usr/bin/osascript - "$summary" <<'OSA'
on run argv
    display dialog ((item 1 of argv) & return & "文件列可能命中缓存。UFS 列包含后台读取，不能当作裸盘峰值。") with title "UFS 只读测速" buttons {"好"} default button "好"
end run
OSA

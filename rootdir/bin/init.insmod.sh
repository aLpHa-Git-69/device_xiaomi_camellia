#!/vendor/bin/sh
export PATH="/vendor/bin:/system/bin:$PATH"

########################################################
### init.insmod.cfg format:                          ###
### -----------------------------------------------  ###
### [insmod|setprop|enable|modprobe] [path|propname] ###
########################################################

if [ $# -eq 1 ]; then
  cfg_file=$1
else
  exit 1
fi

if [ -f "$cfg_file" ]; then
  while IFS="|" read -r action arg
  do
    case "$action" in
      "insmod")
        insmod "$arg"
        ;;
      "setprop")
        times=1
        setprop "$arg" 1
        while [ "$?" -ne 0 ]
        do
          if [ $times -gt 128 ]; then
            break
          fi
          times=$((times + 1))
          setprop "$arg" 1
        done
        ;;
      "enable")
        echo 1 > "$arg"
        ;;
      "modprobe")
        insmod_arg="${arg}"
        for partition in system_dlkm vendor_dlkm vendor
        do
          modules_dir_base="/${partition}/lib/modules"
          if [ "$partition" = "vendor" ] && [ -L "$modules_dir_base" ]; then
            continue
          fi
          for modules_dir in ${modules_dir_base}/*/ ${modules_dir_base}
          do
            if [ ! -f "${modules_dir}/modules.load" ]; then
              continue
            fi
            case "${insmod_arg}" in
              "-b *" | "-b")
                load_arg="-b $(cat ${modules_dir}/modules.load)"
                ;;
              "*" | "")
                load_arg="$(cat ${modules_dir}/modules.load)"
                ;;
            esac
            echo "init.insmod.sh: modprobe -d ${modules_dir}" > /dev/kmsg
            modprobe -a -d "${modules_dir}" ${load_arg}
            echo "init.insmod.sh: modprobe ${modules_dir} rc=$?" > /dev/kmsg
          done
        done
        # Ensure mtk_mm & mtk_mm-uncached DMA-BUF heap devnodes exist (minors 2 & 3)
        if [ ! -e /dev/dma_heap/mtk_mm ] && [ -r /sys/class/dma_heap/system/dev ]; then
          IFS=: read -r dma_major _ < /sys/class/dma_heap/system/dev
          if [ -n "$dma_major" ]; then
            mkdir -p /dev/dma_heap
            [ -e /dev/dma_heap/mtk_mm ] || mknod /dev/dma_heap/mtk_mm c "$dma_major" 2
            [ -e /dev/dma_heap/mtk_mm-uncached ] || mknod /dev/dma_heap/mtk_mm-uncached c "$dma_major" 3
            chmod 0444 /dev/dma_heap/mtk_mm /dev/dma_heap/mtk_mm-uncached
            chown system:system /dev/dma_heap/mtk_mm /dev/dma_heap/mtk_mm-uncached
            echo "init.insmod.sh: created /dev/dma_heap/mtk_mm{,-uncached} (major=$dma_major)" > /dev/kmsg
          fi
        fi
        ;;
    esac
  done < "$cfg_file"
else
  exit 2
fi

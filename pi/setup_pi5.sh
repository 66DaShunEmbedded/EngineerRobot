#!/bin/bash
set -e

echo "========================================="
echo "开始执行树莓派 5 系统初始化配置..."
echo "========================================="

# 1. 解除 USB 电流限制并输出当前电源状态
CONFIG_TXT="/boot/firmware/config.txt"
if [ -f "$CONFIG_TXT" ]; then
    if grep -q "^usb_max_current_enable=" "$CONFIG_TXT"; then
        sudo sed -i 's/^usb_max_current_enable=.*/usb_max_current_enable=1/' "$CONFIG_TXT"
    else
        echo "usb_max_current_enable=1" | sudo tee -a "$CONFIG_TXT" > /dev/null
    fi
    echo "[1/3] 已写入 usb_max_current_enable=1 到 $CONFIG_TXT (重启后生效)"
else
    echo "[1/3] 未找到 $CONFIG_TXT，请检查系统版本"
fi

echo "      当前电源状态检测:"
echo "      - 节流/欠压状态 (0x0为完美): $(vcgencmd get_throttled)"
if vcgencmd pmic_read_adc >/dev/null 2>&1; then
    echo "      - 主板输入电压 (EXT5V_V): $(vcgencmd pmic_read_adc | grep EXT5V_V | awk '{print $2}')"
fi

# 2. 限制 systemd-journald 日志最大内存占用 (防止 OverlayFS 下内存缓慢耗尽)
JOURNAL_CONF="/etc/systemd/journald.conf"
if [ -f "$JOURNAL_CONF" ]; then
    sudo sed -i 's/^#*RuntimeMaxUse=.*/RuntimeMaxUse=50M/' "$JOURNAL_CONF"
    sudo sed -i 's/^#*SystemMaxUse=.*/SystemMaxUse=50M/' "$JOURNAL_CONF"
    sudo systemctl restart systemd-journald
    echo "[2/3] 已将日志最大占用限制为 50M 并重启日志服务"
fi

# 3. 关闭 WayVNC 的安全验证与加密限制 (兼容所有传统 VNC 客户端)
WAYVNC_SYS_CONF="/etc/wayvnc/config"
if [ -f "$WAYVNC_SYS_CONF" ]; then
    sudo sed -i 's/^enable_auth=.*/enable_auth=false/' "$WAYVNC_SYS_CONF"
    sudo sed -i 's/^enable_pam=.*/#enable_pam=false/' "$WAYVNC_SYS_CONF"
    sudo sed -i 's/^private_key_file=/#private_key_file=/' "$WAYVNC_SYS_CONF"
    sudo sed -i 's/^certificate_file=/#certificate_file=/' "$WAYVNC_SYS_CONF"
    sudo sed -i 's/^rsa_private_key_file=/#rsa_private_key_file=/' "$WAYVNC_SYS_CONF"
    echo "[3/3] 已关闭 $WAYVNC_SYS_CONF 中的安全认证与加密"
else
    echo "[3/3] 未找到 $WAYVNC_SYS_CONF，请确认已在 raspi-config 中开启 VNC"
fi

# 如果存在用户级 wayvnc 配置也一并处理
USER_WAYVNC_CONF="$HOME/.config/wayvnc/config"
if [ -f "$USER_WAYVNC_CONF" ]; then
    sed -i 's/^enable_auth=.*/enable_auth=false/' "$USER_WAYVNC_CONF"
    echo "      已同步修改用户级配置 $USER_WAYVNC_CONF"
fi

# 尝试重启 wayvnc 服务使配置立即生效
if systemctl is-active --quiet wayvnc; then
    sudo systemctl restart wayvnc
    echo "      已重启 wayvnc 服务"
fi

echo "========================================="
echo "配置全部完成！请确认上方输出无误后："
echo "1. 运行 sudo raspi-config 开启 OverlayFS (包含 boot 分区保护)"
echo "2. 重启树莓派使所有配置正式生效"
echo "========================================="
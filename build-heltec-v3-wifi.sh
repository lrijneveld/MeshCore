#!/usr/bin/env bash
#
# Quick-build script for Heltec_v3 WiFi companion firmware
# Allows building with custom WiFi credentials without editing platformio.ini
#

set -e

# Ensure ~/.local/bin is in PATH (where pip installs binaries)
export PATH="$HOME/.local/bin:$PATH"

# Check and install PlatformIO if needed
ensure_platformio() {
  if command -v pio &> /dev/null; then
    return 0
  fi

  echo "PlatformIO not found. Installing..."

  # Check if pip is available
  if command -v pip3 &> /dev/null; then
    pip3 install --user platformio
  elif command -v pip &> /dev/null; then
    pip install --user platformio
  else
    echo "Error: pip not found. Please install Python and pip first."
    exit 1
  fi

  # Verify installation
  if ! command -v pio &> /dev/null; then
    echo "Error: PlatformIO installation failed or 'pio' not found in PATH."
    echo "Try running: export PATH=\"\$HOME/.local/bin:\$PATH\""
    exit 1
  fi

  echo "PlatformIO installed successfully."
}

usage() {
  cat <<EOF
Usage: $0 --ssid <ssid> --password <password> [options]

Build Heltec_v3 WiFi companion firmware with custom WiFi credentials.

Required arguments:
  --ssid <ssid>         WiFi network name
  --password <password> WiFi password

Optional arguments:
  --version <version>   Firmware version (default: "dev")
  --ip <ip>             Static IP address (enables static IP mode)
  --netmask <netmask>   Subnet mask (required if --ip is set)
  --gateway <gateway>   Gateway address (required if --ip is set)
  --dns <dns>           DNS server address (required if --ip is set)
  -h, --help            Show this help message

Example (DHCP):
  $0 --ssid "MyNetwork" --password "MyPassword123"

Example (Static IP):
  $0 --ssid "MyNetwork" --password "MyPassword123" --ip "192.168.1.100" --netmask "255.255.255.0" --gateway "192.168.1.1" --dns "8.8.8.8"
EOF
}

# Parse arguments
WIFI_SSID=""
WIFI_PASSWORD=""
FIRMWARE_VERSION="dev"
STATIC_IP=""
NETMASK=""
GATEWAY=""
DNS=""

while [[ $# -gt 0 ]]; do
  case $1 in
    --ssid)
      WIFI_SSID="$2"
      shift 2
      ;;
    --password)
      WIFI_PASSWORD="$2"
      shift 2
      ;;
    --version)
      FIRMWARE_VERSION="$2"
      shift 2
      ;;
    --ip)
      STATIC_IP="$2"
      shift 2
      ;;
    --netmask)
      NETMASK="$2"
      shift 2
      ;;
    --gateway)
      GATEWAY="$2"
      shift 2
      ;;
    --dns)
      DNS="$2"
      shift 2
      ;;
    -h|--help)
      usage
      exit 0
      ;;
    *)
      echo "Error: Unknown argument: $1"
      usage
      exit 1
      ;;
  esac
done

# Validate required arguments
if [ -z "$WIFI_SSID" ]; then
  echo "Error: --ssid is required"
  usage
  exit 1
fi

if [ -z "$WIFI_PASSWORD" ]; then
  echo "Error: --password is required"
  usage
  exit 1
fi

# Validate static IP configuration (if any static IP option is set, all must be set)
if [ -n "$STATIC_IP" ] || [ -n "$NETMASK" ] || [ -n "$GATEWAY" ] || [ -n "$DNS" ]; then
  if [ -z "$STATIC_IP" ]; then
    echo "Error: --ip is required when using static IP configuration"
    usage
    exit 1
  fi
  if [ -z "$NETMASK" ]; then
    echo "Error: --netmask is required when using static IP configuration"
    usage
    exit 1
  fi
  if [ -z "$GATEWAY" ]; then
    echo "Error: --gateway is required when using static IP configuration"
    usage
    exit 1
  fi
  if [ -z "$DNS" ]; then
    echo "Error: --dns is required when using static IP configuration"
    usage
    exit 1
  fi
fi

# Ensure PlatformIO is installed
ensure_platformio

# Build target
BUILD_TARGET="Heltec_v3_companion_radio_wifi"

# Get git commit sha
COMMIT_HASH=$(git rev-parse --short HEAD)

# Set firmware build date
FIRMWARE_BUILD_DATE=$(date '+%d-%b-%Y')

# Set firmware version string
FIRMWARE_VERSION_STRING="${FIRMWARE_VERSION}-${COMMIT_HASH}"

# Craft filename
FIRMWARE_FILENAME="${BUILD_TARGET}-${FIRMWARE_VERSION_STRING}"

echo "=========================================="
echo "Building Heltec_v3 WiFi Companion Firmware"
echo "=========================================="
echo "SSID: ${WIFI_SSID}"
echo "Version: ${FIRMWARE_VERSION_STRING}"
echo "Build Date: ${FIRMWARE_BUILD_DATE}"
if [ -n "$STATIC_IP" ]; then
  echo "IP Mode: Static"
  echo "  IP: ${STATIC_IP}"
  echo "  Netmask: ${NETMASK}"
  echo "  Gateway: ${GATEWAY}"
  echo "  DNS: ${DNS}"
else
  echo "IP Mode: DHCP"
fi
echo "=========================================="

# Set build flags with custom WiFi credentials
# These will override the defaults in platformio.ini
BUILD_FLAGS="-DWIFI_SSID='\"${WIFI_SSID}\"' -DWIFI_PWD='\"${WIFI_PASSWORD}\"' -DFIRMWARE_BUILD_DATE='\"${FIRMWARE_BUILD_DATE}\"' -DFIRMWARE_VERSION='\"${FIRMWARE_VERSION_STRING}\"'"

# Add static IP flags if configured
if [ -n "$STATIC_IP" ]; then
  BUILD_FLAGS="${BUILD_FLAGS} -DWIFI_STATIC_IP='\"${STATIC_IP}\"' -DWIFI_NETMASK='\"${NETMASK}\"' -DWIFI_GATEWAY='\"${GATEWAY}\"' -DWIFI_DNS='\"${DNS}\"'"
fi

export PLATFORMIO_BUILD_FLAGS="${BUILD_FLAGS}"

echo "Build flags: ${PLATFORMIO_BUILD_FLAGS}"
echo ""

# Create output directory
mkdir -p out

# Build firmware
echo "Building firmware..."
pio run -e ${BUILD_TARGET}

# Create merged binary for ESP32 fresh install
if [ -f .pio/build/${BUILD_TARGET}/firmware.bin ]; then
  echo "Creating merged binary..."
  pio run -t mergebin -e ${BUILD_TARGET}
fi

# Copy output files to out/ directory
echo "Copying output files..."
cp .pio/build/${BUILD_TARGET}/firmware.bin out/${FIRMWARE_FILENAME}.bin 2>/dev/null || true
cp .pio/build/${BUILD_TARGET}/firmware-merged.bin out/${FIRMWARE_FILENAME}-merged.bin 2>/dev/null || true

echo ""
echo "=========================================="
echo "Build complete!"
echo "=========================================="
echo "Output files:"
if [ -f out/${FIRMWARE_FILENAME}.bin ]; then
  echo "  out/${FIRMWARE_FILENAME}.bin"
fi
if [ -f out/${FIRMWARE_FILENAME}-merged.bin ]; then
  echo "  out/${FIRMWARE_FILENAME}-merged.bin (for fresh installs)"
fi
echo ""
echo "To flash (fresh install):"
echo "  esptool.py --chip esp32s3 write_flash 0x0 out/${FIRMWARE_FILENAME}-merged.bin"
echo ""
echo "To flash (OTA update):"
echo "  Use out/${FIRMWARE_FILENAME}.bin"

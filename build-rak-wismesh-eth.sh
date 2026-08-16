#!/usr/bin/env bash
#
# Quick-build script for the RAK WisMesh Ethernet companion firmware
# (RAK4631 / nRF52840 + RAK13800 WIZnet W5100S Ethernet on a WisBlock base).
#
# Builds the companion_radio firmware that serves the MeshCore TCP companion
# protocol (default port 5000) over the wired Ethernet/PoE link, so an on-network
# client (phone app, MQTT adapter, etc.) connects just like it would to a WiFi
# companion. Defaults to DHCP; pass --ip/--netmask/--gateway/--dns for a static IP.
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
Usage: $0 [options]

Build RAK WisMesh Ethernet companion firmware (RAK4631 + RAK13800 W5100S).

Optional arguments:
  --version <version>   Firmware version (default: "dev")
  --port <port>         TCP port for the companion protocol (default: 5000)
  --ip <ip>             Static IP address (enables static IP mode)
  --netmask <netmask>   Subnet mask (required if --ip is set)
  --gateway <gateway>   Gateway address (required if --ip is set)
  --dns <dns>           DNS server address (required if --ip is set)
  -h, --help            Show this help message

Example (DHCP):
  $0

Example (Static IP):
  $0 --ip "192.168.1.100" --netmask "255.255.255.0" --gateway "192.168.1.1" --dns "8.8.8.8"
EOF
}

# Parse arguments
FIRMWARE_VERSION="dev"
TCP_PORT="5000"
STATIC_IP=""
NETMASK=""
GATEWAY=""
DNS=""

while [[ $# -gt 0 ]]; do
  case $1 in
    --version)
      FIRMWARE_VERSION="$2"
      shift 2
      ;;
    --port)
      TCP_PORT="$2"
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
BUILD_TARGET="RAK_4631_companion_radio_eth"

# Get git commit sha
COMMIT_HASH=$(git rev-parse --short HEAD)

# Set firmware build date
FIRMWARE_BUILD_DATE=$(date '+%d-%b-%Y')

# Set firmware version string
FIRMWARE_VERSION_STRING="${FIRMWARE_VERSION}-${COMMIT_HASH}"

# Craft filename
FIRMWARE_FILENAME="${BUILD_TARGET}-${FIRMWARE_VERSION_STRING}"

echo "=========================================="
echo "Building RAK WisMesh Ethernet Companion Firmware"
echo "=========================================="
echo "Version: ${FIRMWARE_VERSION_STRING}"
echo "Build Date: ${FIRMWARE_BUILD_DATE}"
echo "TCP Port: ${TCP_PORT}"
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

# Set build flags. These override the defaults in platformio.ini.
BUILD_FLAGS="-DTCP_PORT=${TCP_PORT} -DFIRMWARE_BUILD_DATE='\"${FIRMWARE_BUILD_DATE}\"' -DFIRMWARE_VERSION='\"${FIRMWARE_VERSION_STRING}\"'"

# Add static IP flags if configured
if [ -n "$STATIC_IP" ]; then
  BUILD_FLAGS="${BUILD_FLAGS} -DETH_STATIC_IP='\"${STATIC_IP}\"' -DETH_NETMASK='\"${NETMASK}\"' -DETH_GATEWAY='\"${GATEWAY}\"' -DETH_DNS='\"${DNS}\"'"
fi

export PLATFORMIO_BUILD_FLAGS="${BUILD_FLAGS}"

echo "Build flags: ${PLATFORMIO_BUILD_FLAGS}"
echo ""

# Create output directory
mkdir -p out

# Build firmware
echo "Building firmware..."
pio run -e ${BUILD_TARGET}

# Convert to UF2 for the nRF52 drag-drop bootloader
if [ -f .pio/build/${BUILD_TARGET}/firmware.hex ]; then
  echo "Creating UF2..."
  python3 bin/uf2conv/uf2conv.py .pio/build/${BUILD_TARGET}/firmware.hex -c -o .pio/build/${BUILD_TARGET}/firmware.uf2 -f 0xADA52840
fi

# Copy output files to out/ directory
echo "Copying output files..."
cp .pio/build/${BUILD_TARGET}/firmware.uf2 out/${FIRMWARE_FILENAME}.uf2 2>/dev/null || true
cp .pio/build/${BUILD_TARGET}/firmware.hex out/${FIRMWARE_FILENAME}.hex 2>/dev/null || true
cp .pio/build/${BUILD_TARGET}/firmware.zip out/${FIRMWARE_FILENAME}.zip 2>/dev/null || true

echo ""
echo "=========================================="
echo "Build complete!"
echo "=========================================="
echo "Output files:"
if [ -f out/${FIRMWARE_FILENAME}.uf2 ]; then
  echo "  out/${FIRMWARE_FILENAME}.uf2 (drag-drop install)"
fi
if [ -f out/${FIRMWARE_FILENAME}.hex ]; then
  echo "  out/${FIRMWARE_FILENAME}.hex"
fi
if [ -f out/${FIRMWARE_FILENAME}.zip ]; then
  echo "  out/${FIRMWARE_FILENAME}.zip (adafruit-nrfutil OTA package)"
fi
echo ""
echo "To flash (UF2 bootloader):"
echo "  1. Double-tap the RAK4631 reset button to enter the bootloader"
echo "  2. A USB drive (e.g. RAK4631/FTHR840BOOT) appears"
echo "  3. Copy out/${FIRMWARE_FILENAME}.uf2 onto that drive; it reboots when done"
echo ""
echo "Ensure the RAK13800 is in a WisBlock IO slot and an Ethernet cable is connected."

#!/bin/bash
# CineTOS server on Unraid. Copy the whole repository to /mnt/user/appdata/cinetos, then run this script.
# It builds the image, then creates the container. To update, copy the new files and run it again: your settings are kept
# (Docker page > cinetos > Edit).
set -e
DATA=/mnt/user/appdata/cinetos
TEMPLATE=/boot/config/plugins/dockerMan/templates-user/my-cinetos.xml
cd "$(dirname "$0")/.."
docker build -t cinetos:latest server
mkdir -p $DATA/cache $DATA/posters
chown 99:100 $DATA/cache $DATA/posters
if [ ! -f $TEMPLATE ]; then
  cp unraid/my-cinetos.xml $TEMPLATE
  echo "Template added. Docker page > Add container > cinetos: choose the folder of your films, then Apply."
  exit
fi
/usr/local/emhttp/plugins/dynamix.docker.manager/scripts/rebuild_container cinetos
docker start cinetos

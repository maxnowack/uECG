#!/bin/sh

#the build id is the commit, but only for a tree without changes to tracked files
if [ -z "$(git status --porcelain --untracked-files=no 2>/dev/null)" ]; then
	FW_BUILD_ID=$(git rev-parse HEAD | cut -c1-8)
else
	FW_BUILD_ID=0
fi
echo "firmware build id: $FW_BUILD_ID"

podman machine start || true > /dev/null 2>&1
podman run -it  -v ./:/data arm-none-eabi-gcc sh -c "cd uECG_v5 && make clean && make FW_BUILD_ID=$FW_BUILD_ID"

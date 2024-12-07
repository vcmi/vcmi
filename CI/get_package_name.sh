#!/bin/sh

echo "Using Github environment variables!"
TMP_JOBID="$GITHUB_RUN_ID"
TMP_BRANCH=$(basename ${GITHUB_REF#refs/heads/})
TMP_PRID="$PULL_REQUEST"
TMP_COMMIT=$(git rev-parse --short "$GITHUB_SHA")

VCMI_PACKAGE_FILE_NAME="${TMP_JOBID}-vcmi"
VCMI_PACKAGE_BUILD="${TMP_COMMIT}"
VCMI_PACKAGE_NAME_SUFFIX=""
VCMI_PACKAGE_GOLDMASTER="OFF"
VCMI_PACKAGE_UPDATE_CHANNEL="none"
if [ -z "$TMP_PRID" ] || [ "$TMP_PRID" == "false" ]
then
	branch_name=$(echo "$TMP_BRANCH" | sed 's/[^[:alnum:]]\+/_/g')
	VCMI_PACKAGE_FILE_NAME="${VCMI_PACKAGE_FILE_NAME}-branch-${branch_name}-${TMP_COMMIT}"
	if [ "${branch_name}" != "googleplay" ];
	then
		VCMI_PACKAGE_NAME_SUFFIX="(branch ${branch_name})"
	else
		VCMI_PACKAGE_GOLDMASTER="ON"
	fi
	case "${branch_name}" in
		googleplay) VCMI_PACKAGE_UPDATE_CHANNEL="stable" ;;
		beta|develop) VCMI_PACKAGE_UPDATE_CHANNEL="${branch_name}" ;;
	esac
else
	VCMI_PACKAGE_FILE_NAME="${VCMI_PACKAGE_FILE_NAME}-PR-${TMP_PRID}-${TMP_COMMIT}"
	VCMI_PACKAGE_NAME_SUFFIX="(PR ${TMP_PRID})"
fi

# Release builds are identified by version alone - commit hash is only useful for development builds
if [ "$VCMI_PACKAGE_GOLDMASTER" = "ON" ]
then
	VCMI_PACKAGE_BUILD=""
fi

echo "VCMI_PACKAGE_FILE_NAME=${VCMI_PACKAGE_FILE_NAME}"
echo "VCMI_PACKAGE_BUILD=${VCMI_PACKAGE_BUILD}"
echo "VCMI_PACKAGE_NAME_SUFFIX=${VCMI_PACKAGE_NAME_SUFFIX}"
echo "VCMI_PACKAGE_GOLDMASTER=${VCMI_PACKAGE_GOLDMASTER}"
echo "VCMI_PACKAGE_UPDATE_CHANNEL=${VCMI_PACKAGE_UPDATE_CHANNEL}"

export VCMI_PACKAGE_FILE_NAME
export VCMI_PACKAGE_BUILD
export VCMI_PACKAGE_NAME_SUFFIX
export VCMI_PACKAGE_GOLDMASTER
export VCMI_PACKAGE_UPDATE_CHANNEL

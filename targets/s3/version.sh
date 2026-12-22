#!/bin/sh
# Prints s3_version.h: the version, and the UTC day of the commit as the date of
# the build, so that the same sources give the same image. SOURCE_DATE_EPOCH
# comes first, and sources without git say the year of the first release.
set -eu
cd "$(dirname "$0")/../.."
sed 's/.*/#define S3_VERSION "&"/' version.txt
built=${SOURCE_DATE_EPOCH:-$(git log -1 --format=%ct 2>/dev/null || true)}
echo "#define S3_BUILT INT64_C($((${built:-1767225600} / 86400 * 86400)))"

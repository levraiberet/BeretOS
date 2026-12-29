#!/bin/sh
. /usr/lib/beretos/common.sh
GARDIEN_API=$(option api oui) GARDIEN_SANTE=$(option sante oui)
export GARDIEN_API GARDIEN_SANTE
exec gardien garde

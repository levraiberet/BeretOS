export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
# Heure de Paris, ete et hiver (musl n'a pas besoin de tzdata).
export TZ=CET-1CEST,M3.5.0,M10.5.0/3
# Par SSH : vim, gcc, git... viennent des logiciels du SSD.
command_not_found_handle() { atelier "$@"; }

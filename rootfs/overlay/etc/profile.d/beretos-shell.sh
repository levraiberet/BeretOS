# Interactive shells, over SSH and in the desktop terminal: colors, and Tab completion of `beretos`.
# The answers come from `beretos` itself (beretos __complete), so there is nothing to keep in sync here.
case $- in *i*) ;; *) return 0 ;; esac
[ -n "$BASH_VERSION" ] || return 0
alias ls='ls --color=auto' ll='ls -lh' grep='grep --color=auto'
PS1='\[\e[1;32m\]\w\[\e[0m\] \$ '
_beretos() {
	local IFS=$'\n'
	COMPREPLY=($(beretos __complete "$COMP_CWORD" "${COMP_WORDS[@]:1}" 2> /dev/null))
	[ "${COMPREPLY[*]}" != __files ] || { COMPREPLY=(); compopt -o default; }
}
complete -F _beretos beretos
[ -n "$BERETOS_HINT" ] || { export BERETOS_HINT=1; printf '\e[2mSystem commands: \e[0;36mberetos help\e[0;2m  (Tab completes)\e[0m\n'; }

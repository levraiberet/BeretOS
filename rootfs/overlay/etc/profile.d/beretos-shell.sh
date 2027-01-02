# Interactive shells, over SSH and in the desktop terminal: colors, prompt, and Tab completion of `beretos`.
# The answers come from `beretos` itself (beretos __complete), so there is nothing to keep in sync here.
case $- in *i*) ;; *) return 0 ;; esac
[ -n "$BASH_VERSION" ] || return 0
alias ls='ls --color=auto' ll='ls -lh' grep='grep --color=auto'
export LS_COLORS='di=1;34:ln=36:ex=32:pi=33:so=35:bd=33:cd=33:or=31:*.tar=35:*.gz=35:*.zip=35:*.xz=35:*.zst=35'
# Folder in blue, then a green mark, red when the last command failed. The machine's name too over SSH.
PS1='\[\e[1;34m\]\w\[\e[0m\] \[\e[$(($? ? 31 : 32))m\]❯\[\e[0m\] '
[ -z "$SSH_CONNECTION" ] || PS1='\[\e[90m\]\h\[\e[0m\] '$PS1
# The desktop terminal shows the likely rest of a command in gray: it needs to know where typing starts (B) and ends (C).
if [ "$TERM_PROGRAM" = beretos ]; then PS1=$PS1'\[\e]133;B\a\]'; PS0='\e]133;C\a'; fi
_beretos() {
	local IFS=$'\n'
	COMPREPLY=($(beretos __complete "$COMP_CWORD" "${COMP_WORDS[@]:1}" 2> /dev/null))
	[ "${COMPREPLY[*]}" != __files ] || { COMPREPLY=(); compopt -o default; }
}
complete -F _beretos beretos
[ -n "$BERETOS_HINT" ] || { export BERETOS_HINT=1; printf '\e[90mType \e[36mberetos help\e[90m to see the system commands. Tab completes.\e[0m\n'; }

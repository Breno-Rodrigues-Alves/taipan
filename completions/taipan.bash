# Bash completion script for taipanc
# Source it or install to /etc/bash_completion.d/taipan

_taipan_completions() {
    local cur prev opts
    COMPREPLY=()
    cur="${COMP_WORDS[COMP_CWORD]}"
    prev="${COMP_WORDS[COMP_CWORD-1]}"

    case "${prev}" in
        taipanc)
            opts="build run check completions --explain --highlight -g --help -h -o --version -V"
            COMPREPLY=( $(compgen -W "${opts}" -- ${cur}) )
            return 0
            ;;
        completions)
            opts="bash zsh fish"
            COMPREPLY=( $(compgen -W "${opts}" -- ${cur}) )
            return 0
            ;;
        -o)
            # filename completion for output path
            COMPREPLY=( $(compgen -f -- ${cur}) )
            return 0
            ;;
        build|run|check)
            COMPREPLY=( $(compgen -f -X '!*.tp' -- ${cur}) )
            return 0
            ;;
    esac

    if [[ ${cur} == -* ]]; then
        opts="--explain --highlight -g --help -h -o --version -V"
        COMPREPLY=( $(compgen -W "${opts}" -- ${cur}) )
    else
        opts="build run check completions"
        COMPREPLY=( $(compgen -W "${opts}" -- ${cur}) )
    fi
}

complete -F _taipan_completions taipanc

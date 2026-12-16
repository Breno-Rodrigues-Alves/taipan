# Fish shell completion script for taipanc
# Place in ~/.config/fish/completions/taipan.fish

complete -c taipanc -f -a 'build' -d 'Compile a .tp file to a native executable'
complete -c taipanc -f -a 'run' -d 'Compile and execute a .tp file'
complete -c taipanc -f -a 'check' -d 'Type/safety check only (no emit)'
complete -c taipanc -f -a 'completions' -d 'Print a shell completion script'

complete -c taipanc -f -a '--explain' -d 'Enable pedagogical logic mentor insights'
complete -c taipanc -f -a '--highlight' -d 'Print ANSI-highlighted source'
complete -c taipanc -f -a '-g' -d 'Emit debug info (DWARF)'
complete -c taipanc -f -a '--help' -d 'Show help'
complete -c taipanc -f -a '-h' -d 'Show help'
complete -c taipanc -f -a '--version' -d 'Show version information'
complete -c taipanc -f -a '-V' -d 'Show version information'

complete -c taipanc -f -a '-o' -d 'Output file' -l -r
complete -c taipanc -f -a 'build run check completions' -d 'Taipan subcommand' -x

complete -c taipanc -f -a '(ls *.tp 2>/dev/null)' -d 'Taipan source files' -x -k -f

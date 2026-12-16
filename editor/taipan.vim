" Taipan (0.1) syntax file for Vim / Neovim
" Filetype: taipan

if exists("b:current_syntax")
  finish
endif

setlocal iskeyword+=_,?

syn keyword taipanKeyword import class fn let pub priv self extern export
syn keyword taipanKeyword return throw true false null when otherwise while
syn keyword taipanKeyword and or not try catch in out clobber
syn keyword taipanType u8 u32 u64 i32 i64 f64 bool void raw
syn keyword taipanMemory queue short medium persistent promote link null

syn match taipanOperator ":=|->|=>|!|==|!=|<=|>=|<<|>>|&&|||"
syn match taipanOperator "[=<>+\\-*/%&|^~!]"

syn region taipanString start=+"+ end=+"+ contains=taipanEscape
syn match taipanEscape "\\\\."

syn match taipanComment "//.*$"
syn region taipanComment start="/\\*" end="\\*/"

syn match taipanNumber "\\b\\d+\\.\\d*\\b"
syn match taipanNumber "\\b\\d+\\b"

syn match taipanIdent "\\b[a-zA-Z_][a-zA-Z0-9_]*\\b"

hi def link taipanKeyword Keyword
hi def link taipanType Type
hi def link taipanMemory Keyword
hi def link taipanControl Keyword
hi def link taipanOperator Operator
hi def link taipanString String
hi def link taipanEscape SpecialChar
hi def link taipanComment Comment
hi def link taipanNumber Number
hi def link taipanIdent Identifier

let b:current_syntax = "taipan"

" Uncomment to auto-detect .tp files:
" au BufNewFile,BufRead *.tp setfiletype taipan

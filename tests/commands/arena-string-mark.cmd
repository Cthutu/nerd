main :: fn () {
    start := temp_arena.mark()
    _ := temp_arena.pr("abc")
    end := temp_arena.mark()
    temp_arena.restore(start)
    prn(temp_arena.string_from(end))
}
¬
127
¬

¬
delete
¬

¬
run
¬
fatal: invalid arena string mark

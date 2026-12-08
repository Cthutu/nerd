use std.io
value :: "{\"result\":{\"signatures\":[{\"label\":\"f(i32, i32)\",\"parameters\":[{\"label\":\"i32\"},{\"label\":\"i32\"}]}],\"activeParameter\":1}}"
main :: fn () { prn(value) }
¬
use std.io

value :: "{\"result\":{\"signatures\":[{\"label\":\"f(i32, "
    +"i32)\",\"parameters\":[\{\"label\":\"i32\"\},\{\"label\":\"i32\"\}]\}],\"activeParameter\":1"
    +"\}\}"

main :: fn () {
    prn(value)
}
¬
use std.io
value :: "prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix prefix {literal} and } trailing braces 😀"
main :: fn () { prn(value) }
¬
use std.io

value :: "prefix prefix prefix prefix prefix prefix prefix prefix prefix "
    +"prefix prefix prefix prefix prefix prefix \{literal\} and \} trailing braces "
    +"😀"

main :: fn () {
    prn(value)
}

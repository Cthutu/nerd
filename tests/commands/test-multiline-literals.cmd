outside :: """
    "{ -- not a comment
    test "not a declaration" {
    """

test {
    helper :: """
        "{ -- still text
        """
}

test "multiline literals keep their lexical boundaries" {
    local := """
        "} -- not a comment
        test "not another declaration" {
        """
    assert outside == "\"{ -- not a comment\ntest \"not a declaration\" {\n"
    assert helper == "\"{ -- still text\n"
    assert local == "\"} -- not a comment\ntest \"not another declaration\" {\n"
}
¬
0
¬
1 tests passed

¬
delete
¬
¬
test

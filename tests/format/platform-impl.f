on "windows" {
Thing :: plex { value i32 }
pub impl Thing {
get :: fn(self:^Self)->i32 {return self.value}
}
}
¬
on "windows" {

    Thing :: plex {
        value i32
    }
    pub impl Thing {

        get :: fn (self: ^Self) -> i32 {
            return self.value
        }

    }

}

¬
main :: fn () {
on "windows" {
-- Keep this comment once.
value := 1
}
return
}
¬
main :: fn () {
    on "windows" {
        -- Keep this comment once.
        value := 1
    }
    return
}


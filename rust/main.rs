fn main() {
    println!("Hello, World!");
let foo: i32 = 69;
    println!("The value of foo is {foo}");

     // This code would not compile without adding "mut".
    let mut foo = 10;
    println!("The value of foo is {foo}");
    foo = 20;
    println!("The value of foo is {foo}");
let foo = 10;
    // This will output "The value of foo is 10"
    println!("The value of foo is {foo}");
    let foo = foo * 2;
    // This will output "The value of foo is 20"
    println!("The value of foo is {foo}");

    let letters = "abc";
    println!("The value of letters is {letters}");

    let letters = letters.len();
println!("The value of letters is {letters}");
let x = {
        println!("this is inside the block");
        1 + 2
    };
    println!("1 + 2 = {x}");

     // Iterate over all integers from 4 to 10
    let mut value = 4;
    while value <= 10 {
         println!("value = {value}");
         value += 1;
}
}

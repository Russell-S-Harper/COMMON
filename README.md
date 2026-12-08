# COMMON

Advances some ideas using Steve Wozniak’s 6502 SWEET16 interpreted byte-code language as inspiration. While the goal of SWEET16 was brevity, the goal of COMMON is functionality. The intent is to make a platform suitable for many commercial, scientific, and engineering applications. My inspiration was [this article](https://sgs.princeton.edu/the-lab/vintage-verification).

For example:

- native type is equivalent to fixed-point decimal ±2147483.647
- easier support for banked memory
- easier support for higher language compilers
- arithmetic operations add, subtract, multiply, divide, and modulus
- inherent overflow/underflow detection
- all control branching is 16-bit relative, for easier relocatable code
- support for custom system/user functions, akin to INT in x86

## v1

My mistakes:

- using base two for the representation, even though 10 bits are close to 1000 for the decimal portion, using true decimal would be better
- concentrating on 6502, even though I enjoyed the mental exercise of using `re2c`, `flex`, and `bison`, I should have written it in C to be portable
- by focusing on 6502 assembler, some things are very difficult, like creating the system functions, or increasing the size of the stack
- trying to pretend to build an entire system from scratch!

## v2

In progress, will fix the issues in V1, and provide a usable product!

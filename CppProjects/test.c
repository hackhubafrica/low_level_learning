#include <stdio.h>

int main(void)
{
    int num1;
    int num2;

    printf("Enter the first number: ");
    if (scanf("%d", &num1) != 1) {
        fprintf(stderr, "Invalid first number\n");
        return 1;
    }

    printf("Enter the second number: ");
    if (scanf("%d", &num2) != 1) {
        fprintf(stderr, "Invalid second number\n");
        return 1;
    }

    printf("The sum of %d and %d is %d.\n", num1, num2, num1 + num2);
    return 0;
}

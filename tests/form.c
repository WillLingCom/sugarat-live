/* Build on the host against the actual firmware validation module. */
#include "luma_setup.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define HOST "192.168.1.35"
#define ORIGIN "https://" HOST
#define TOKEN "0123456789abcdef0123456789abcdef"
int main(void)
{
    char synthetic[514];
    memset(synthetic,'a',sizeof(synthetic));
    memcpy(synthetic,"sk-proj-",8);
    assert(luma_valid_key(synthetic,20));
    assert(luma_valid_key(synthetic,512));
    assert(!luma_valid_key(synthetic,513));
    assert(!luma_valid_key(synthetic,19));
    assert(!luma_valid_key(NULL,0));
    synthetic[4]='\0';
    assert(!luma_valid_key(synthetic,70));
    synthetic[4]='\n';
    assert(!luma_valid_key(synthetic,70));
    synthetic[4]=' ';
    assert(!luma_valid_key(synthetic,70));
    synthetic[4]='-';
    synthetic[0]='x';
    assert(!luma_valid_key(synthetic,70));
    assert(luma_valid_form(HOST,HOST,ORIGIN,TOKEN,TOKEN));
    assert(luma_valid_form(HOST,HOST ":443",ORIGIN,TOKEN,TOKEN));
    assert(!luma_valid_form(HOST,HOST,"http://" HOST,TOKEN,TOKEN));
    assert(!luma_valid_form(HOST,HOST,ORIGIN ".example.org",TOKEN,TOKEN));
    assert(!luma_valid_form(HOST,"example.org",ORIGIN,TOKEN,TOKEN));
    assert(!luma_valid_form(HOST,HOST,ORIGIN,TOKEN "f",TOKEN));
    assert(!luma_valid_form(HOST,HOST,ORIGIN,"",TOKEN));
    assert(!luma_valid_form(HOST,HOST,ORIGIN,"0123456789abcdef0123456789abcde0",TOKEN));
    assert(!luma_valid_form(HOST,HOST,ORIGIN,NULL,TOKEN));
    puts("18 key and origin validation cases passed");
}

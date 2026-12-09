/*
 * @cond
 * The following section will be excluded from the documentation.
 */
/* *********************************************************************************************************************
PicoMite MMBasic

Functions.h

<COPYRIGHT HOLDERS>  Geoff Graham, Peter Mather
Copyright (c) 2021, <COPYRIGHT HOLDERS> All rights reserved.
Redistribution and use in source and binary forms, with or without modification, are permitted provided that the following conditions are met:
1.	Redistributions of source code must retain the above copyright notice, this list of conditions and the following disclaimer.
2.	Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following disclaimer
    in the documentation and/or other materials provided with the distribution.
3.	The name MMBasic be used when referring to the interpreter in any documentation and promotional material and the original copyright message be displayed
    on the console at startup (additional copyright messages may be added).
4.	All advertising materials mentioning features or use of this software must display the following acknowledgement: This product includes software developed
    by the <copyright holder>.
5.	Neither the name of the <copyright holder> nor the names of its contributors may be used to endorse or promote products derived from this software
    without specific prior written permission.
THIS SOFTWARE IS PROVIDED BY <COPYRIGHT HOLDERS> AS IS AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL <COPYRIGHT HOLDERS> BE LIABLE FOR ANY DIRECT,
INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

************************************************************************************************************************/

/* ********************************************************************************
 the C language function associated with commands, functions or operators should be
 declared here
**********************************************************************************/
#if !defined(INCLUDE_COMMAND_TABLE) && !defined(INCLUDE_TOKEN_TABLE)

#define RADCONV (MMFLOAT)57.2957795130823229 // Used when converting degrees -> radians and vice versa
#define Rad(a) (((MMFLOAT)(a)) / RADCONV)

/* Trig shared by the interpreter and the VM; they honour OPTION ANGLE. */
MMFLOAT mm_sin(MMFLOAT t);
MMFLOAT mm_cos(MMFLOAT t);
MMFLOAT mm_tan(MMFLOAT t);
MMFLOAT mm_atn(MMFLOAT x);
MMFLOAT mm_atan2(MMFLOAT y, MMFLOAT x);
MMFLOAT mm_asin(MMFLOAT f);
MMFLOAT mm_acos(MMFLOAT f);

/* String cores: the operation without the parsing. Plain
 * arguments, a destination of at least STRINGSIZE bytes that the caller
 * owns, no sret/targ and no error(): they clamp, and the caller validates.
 * The interpreter's fun_ wrappers and the VM's string opcodes both call
 * them. */
unsigned char * StrLeft(unsigned char * dst, const unsigned char * s, int n);
unsigned char * StrRight(unsigned char * dst, const unsigned char * s, int n);
unsigned char * StrCase(unsigned char * dst, const unsigned char * s, int upper);
unsigned char * StrMid(unsigned char * dst, const unsigned char * s, int spos, int nbr);
unsigned char * StrChar(unsigned char * dst, int c);
unsigned char * StrFill(unsigned char * dst, int ch, int n);
int StrInstr(const unsigned char * s1, const unsigned char * s2, int start);
unsigned char * StrFormat(unsigned char * dst, MMFLOAT f, long long int i64, int isint, int m, int n, int ch);
unsigned char * StrHexOctBin(unsigned char * dst, unsigned long long int i, int width, int base);
int StrVal(const unsigned char * p, MMFLOAT * f, long long int * i);
/* RND and TIMER, for the interpreter and the VM */
MMFLOAT RndVal(void);
MMFLOAT TimerVal(void);

#endif

/*  @endcond */

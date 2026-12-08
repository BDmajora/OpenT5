// Synthetic fixture for tools/audit_fnptr_abi.py (original code, no engine types).
// Calling a function through a pointer type that retypes a floating-point parameter as an integer passes the value in the wrong
// register on x86-64 (it worked on 32-bit cdecl, where everything travelled on the stack). Lines that must be reported carry an
// EXPECT marker; all other lines stay silent.
struct Body;
void Step(Body *body, float seconds);
double Scale(int index);
int Count(Body *body);

typedef void (*StepFn)(Body *, float);

void BadFloatAsDword(Body *b, float t)
{
    ((void (*)(Body *, unsigned int))Step)(b, *(unsigned int *)&t);        // EXPECT: FNPTR
}

void BadResult()
{
    int v = ((int (*)(int))Scale)(3);                                       // EXPECT: FNPTR
    (void)v;
}

void BadIntAsFloat(Body *b)
{
    auto f = (void (*)(Body *, int))Step;                                    // EXPECT: FNPTR
    f(b, 1);
}

void GoodSameSignature(Body *b, float t)
{
    ((void (*)(Body *, float))Step)(b, t);
    StepFn f = Step;
    f(b, t);
}

void GoodPointerRetype(Body *b)
{
    ((int (*)(void *))Count)(b);                                              // a different pointer type, same register class
    ((int (*)(const Body *))Count)(b);
}

void GoodFewerArguments()
{
    ((void (*)(Body *))Step)(nullptr);                                        // a parameter-count difference is not a register-class one
}

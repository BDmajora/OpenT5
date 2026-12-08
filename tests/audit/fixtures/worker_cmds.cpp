// Synthetic fixture for tools/audit_worker_cmds.py (original code, no engine types).
// A job-queue command declares how many bytes of data the queue copies per submission. A literal that was the 32-bit size of
// the data (a pointer: 4 bytes) copies half of it once the data holds an 8-byte pointer. Lines that must be reported carry an
// EXPECT marker; all other lines stay silent.
struct jqModule;
struct jqWorkerCmd
{
    jqModule *module;
    unsigned int dataSize;
};
struct WorkerCmdConditional;

void Sys_AddWorkerCmdInternal(jqWorkerCmd *name, unsigned char *data, WorkerCmdConditional *cond);

struct View;
struct Pair { View *view; int count; };

jqModule *g_module;
jqWorkerCmd viewCmd = { g_module, 4u };                  // a View *: 4 bytes in the 32-bit build
jqWorkerCmd pairCmd = { g_module, 8u };                  // a Pair
jqWorkerCmd goodViewCmd = { g_module, sizeof(View *) };
jqWorkerCmd goodPairCmd = { g_module, sizeof(Pair) };
jqWorkerCmd smallCmd = { g_module, 4u };                 // an int: 4 bytes everywhere

void Submit(View *view, Pair pair, int small)
{
    Sys_AddWorkerCmdInternal(&viewCmd, (unsigned char *)&view, nullptr);          // EXPECT: WORKER
    Sys_AddWorkerCmdInternal(&pairCmd, (unsigned char *)&pair, nullptr);          // EXPECT: WORKER
    Sys_AddWorkerCmdInternal(&goodViewCmd, (unsigned char *)&view, nullptr);
    Sys_AddWorkerCmdInternal(&goodPairCmd, (unsigned char *)&pair, nullptr);
    Sys_AddWorkerCmdInternal(&smallCmd, (unsigned char *)&small, nullptr);
    Sys_AddWorkerCmdInternal(&viewCmd, (unsigned char *)&view, nullptr); // audit:size-ok fixture: deliberate
}

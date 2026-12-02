#include <error.h>
#include <stdio.h>
#include <ulib.h>

static volatile int value __attribute__((aligned(4096)));
static int status_slot __attribute__((aligned(4096)));

int main(void)
{
    value = 7;
    status_slot = -1;
    int observer = fork();
    assert(observer >= 0);
    if (observer == 0)
    {
        value = 9;
        const volatile int *status = &status_slot;
        for (int i = 0; i < 20; i++)
        {
            assert(*status == -1);
            yield();
        }
        return value;
    }

    int worker = fork();
    assert(worker >= 0);
    if (worker == 0)
    {
        assert(value == 7);
        return 37;
    }
    assert(waitpid(worker, &status_slot) == 0 && status_slot == 37);
    assert(value == 7);
    assert(waitpid(observer, &status_slot) == 0 && status_slot == 9);
    assert(value == 7);
    value = 11;
    assert(value == 11);
    cprintf("cowcheck: private writes and kernel wait copyout pass.\n");

    int readonly = fork();
    assert(readonly >= 0);
    if (readonly == 0)
    {
        asm volatile("sb zero, 0(%0)" :: "r"((uintptr_t)main) : "memory");
        return 0;
    }
    assert(waitpid(readonly, &status_slot) == 0 && status_slot == -E_FAULT);
    cprintf("cowcheck: read-only text stays protected.\n");
    return 0;
}

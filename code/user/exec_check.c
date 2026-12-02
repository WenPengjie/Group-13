#include <elf.h>
#include <error.h>
#include <stdio.h>
#include <ulib.h>

int main(void)
{
    struct {
        struct elfhdr header;
        struct proghdr segment;
        uint32_t code[3];
    } image = {
        .header = {
            .e_magic = ELF_MAGIC, .e_elf = {2, 1, 1},
            .e_type = 2, .e_machine = 243, .e_version = 1,
            .e_entry = 0x900000, .e_phoff = sizeof(struct elfhdr),
            .e_ehsize = sizeof(struct elfhdr),
            .e_phentsize = sizeof(struct proghdr), .e_phnum = 1,
        },
        .segment = {
            .p_type = ELF_PT_LOAD, .p_flags = ELF_PF_R | ELF_PF_X,
            .p_offset = sizeof(struct elfhdr) + sizeof(struct proghdr),
            .p_va = 0x900000, .p_filesz = 12, .p_memsz = 12, .p_align = 4,
        },
        .code = {0x00100513, 0x02500593, 0x00000073}, // li a0,1; li a1,37; ecall
    };
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        int before = getpid();
        assert(exec("short", &image, sizeof(image.header) - 1) == -E_INVAL_ELF);
        assert(exec("invalid-ptr", (const void *)1, sizeof(image)) == -E_INVAL);
        image.segment.p_filesz++;
        assert(exec("bad-segment", &image, sizeof(image)) == -E_INVAL_ELF);
        image.segment.p_filesz--;
        assert(getpid() == before);
        exec("replacement", &image, sizeof(image));
        panic("exec returned after a valid image");
    }
    int code;
    assert(waitpid(pid, &code) == 0 && code == 37);
    cprintf("exec_check: invalid images return, valid image exits with 37.\n");
    return 0;
}

#include "cpu_common.h"

/* 每个阶段通过 CPU 结构体中的暂存值传递数据。请补全以下六个阶段。 */
void fetch(CPU *cpu)
/* TODO: 校验指令和寄存器编码，处理 halt，读取寄存器字节和立即数，计算并更新 valP。*/
{
    uint64_t byte0 = read_mem(cpu, cpu->pc, 1);
    if (cpu->stat != AOK) return;

    cpu->icode = (int)(byte0 >> 4);
    cpu->ifun = (int)(byte0 & 15);

    if (cpu->icode > I_POPQ) {
        cpu->stat = INS;
        return;
    }

    if (cpu->icode == I_HALT) {
        cpu->stat = HLT;
        cpu->valP = cpu->pc + 1;
        return;
    }

    int need_reg = cpu->icode == I_RRMOVQ || cpu->icode == I_IRMOVQ ||
                   cpu->icode == I_RMMOVQ || cpu->icode == I_MRMOVQ ||
                   cpu->icode == I_ALU || cpu->icode == I_PUSHQ ||
                   cpu->icode == I_POPQ;

    int need_valC = cpu->icode == I_IRMOVQ || cpu->icode == I_RMMOVQ ||
                    cpu->icode == I_MRMOVQ || cpu->icode == I_JMP ||
                    cpu->icode == I_CALL;

    uint64_t offset = cpu->pc + 1;
    cpu->rA = cpu->rB = RNONE;

    if (need_reg) {
        uint64_t reg_byte = read_mem(cpu, offset, 1);
        if (cpu->stat != AOK) return;
        cpu->rA = (int)(reg_byte >> 4);
        cpu->rB = (int)(reg_byte & 15);
        offset += 1;
    }

    if (need_valC) {
        cpu->valC = read_mem(cpu, offset, 8);
        if (cpu->stat != AOK) return;
        offset += 8;
    }

    cpu->valP = offset;
    
}


void decode(CPU *cpu)
{
    /* TODO: 根据指令选择源寄存器，将读取的值写入 valA 和 valB。
       栈操作隐式使用 RSP，RNONE 对应的值为 0。 */

    int srcA = RNONE;
    int srcB = RNONE;

    /* srcA */
    switch (cpu->icode) {
    case I_RRMOVQ:               /* 因为comvXX的icode和RRMOVQ一样也是2，所以这种情况含 cmovXX */
    case I_RMMOVQ:
    case I_ALU:
    case I_PUSHQ:
        srcA = cpu->rA;
        break;
    case I_POPQ:
    case I_RET:
        srcA = RSP;
        break;
    default:
        break;
    }

    /* srcB */
    switch (cpu->icode) {
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
        srcB = cpu->rB;
        break;
    case I_PUSHQ:
    case I_POPQ:
    case I_CALL:
    case I_RET:
        srcB = RSP;
        break;
    default:
        break;
    }

    cpu->valA = (srcA == RNONE) ? 0 : cpu->reg[srcA];
    cpu->valB = (srcB == RNONE) ? 0 : cpu->reg[srcB];
}


void execute(CPU *cpu)
{
    /* TODO: 选择 ALU 操作数并计算 valE。OPq 更新 ZF、SF、OF。
       条件传送和跳转使用 check_cond 计算 cnd。使用无符号运算实现 64 位回绕。 */

    cpu->valE = 0;
    cpu->cnd = 0;

    uint64_t aluA = 0;
    uint64_t aluB = 0;

    /* aluA */
    switch (cpu->icode) {
    case I_RRMOVQ:
    case I_ALU:
        aluA = cpu->valA;
        break;
    case I_IRMOVQ:
    case I_RMMOVQ:
    case I_MRMOVQ:
        aluA = cpu->valC;              /* 立即数 or 内存偏移量 */
        break;
    case I_CALL:
    case I_PUSHQ:
        aluA = (uint64_t)-8;           /* 无符号64位的-8 */
        break;
    case I_RET:
    case I_POPQ:
        aluA = 8;
        break;
    default:
        break;
    }

    /* aluB */
    switch (cpu->icode) {
    case I_RMMOVQ:
    case I_MRMOVQ:
    case I_ALU:
    case I_CALL:
    case I_PUSHQ:
    case I_RET:
    case I_POPQ:
        aluB = cpu->valB;
        break;
    default:
        break;
    }

    if (cpu->icode == I_ALU) {
        uint64_t r;
        switch (cpu->ifun) {
        case 0:  r = aluB + aluA; break;   /* addq */
        case 1:  r = aluB - aluA; break;   /* subq rA,rB 算的是 rB - rA */
        case 2:  r = aluB & aluA; break;   /* andq */
        default: r = aluB ^ aluA; break;   /* xorq（ifun == 3） */
        }
        cpu->valE = r;

        cpu->zf = (r == 0);
        cpu->sf = (int)((r >> 63) & 1);

        /* 溢出用位运算判，避免写出有符号溢出（在 C 里是未定义行为）：
           addq 溢出 <=> 两个加数同号、且结果与它们异号
           subq 溢出 <=> 减数与被减数异号、且结果与被减数异号 */
        if (cpu->ifun == 0)
            cpu->of = (int)(((aluA ^ r) & (aluB ^ r)) >> 63);
        else if (cpu->ifun == 1)
            cpu->of = (int)(((aluB ^ aluA) & (aluB ^ r)) >> 63);
        else
            cpu->of = 0;                   /* andq / xorq 永远不溢出 */
    } else {
        /* 其余指令：只是算一个地址或新栈指针 */
        cpu->valE = aluB + aluA;
    }

    /* cnd */
    if (cpu->icode == I_RRMOVQ || cpu->icode == I_JMP)
        cpu->cnd = check_cond(cpu, cpu->ifun);
}


void memory_stage(CPU *cpu)
{
    /* TODO: 根据指令访问内存。pushq 写入 valA，call 写入 valP。
       读取操作将结果写入 valM，使用 read_mem 和 write_mem 检查地址。 */
    cpu->valM = 0;

    switch (cpu->icode) {
    case I_RMMOVQ:
    case I_PUSHQ:
        /* 写到 valE ，写的数据是 valA */
        write_mem(cpu, cpu->valE, 8, cpu->valA);
        break;

    case I_CALL:
        /* 把返回地址 valP 压栈；写地址是 rsp-8 */
        write_mem(cpu, cpu->valE, 8, cpu->valP);
        break;

    case I_MRMOVQ:
        /* 基址 + 偏移 = valE */
        cpu->valM = read_mem(cpu, cpu->valE, 8);
        break;

    case I_POPQ:
    case I_RET:
        /* 关键：读的是 valA（旧 rsp），不是 valE（rsp+8）。
           rsp+8 只是算给写回用的新栈指针。 */
        cpu->valM = read_mem(cpu, cpu->valA, 8);
        break;

    default:
        break;
    }
}


void write_back(CPU *cpu)
{
    /* TODO: 选择 dstE、dstM 并写入寄存器。
       若两者均为 RSP，valM 应覆盖 valE。 */

    int dstE = RNONE;
    int dstM = RNONE;

    switch (cpu->icode) {
    case I_RRMOVQ:
        if (cpu->cnd) dstE = cpu->rB;
        break;
    case I_IRMOVQ:
    case I_ALU:
        dstE = cpu->rB;
        break;
    case I_PUSHQ:
    case I_POPQ:
    case I_CALL:
    case I_RET:
        dstE = RSP;
        break;
    default:
        break;
    }

    if (cpu->icode == I_MRMOVQ || cpu->icode == I_POPQ)
        dstM = cpu->rA;

    /* 先写 valE 再写 valM：
       popq %rsp 时两者都是 rsp，后写的 valM 会自然覆盖掉 rsp+8，
       这正是规范要求的行为，不需要额外写 if。 */
    if (dstE != RNONE) cpu->reg[dstE] = cpu->valE;
    if (dstM != RNONE) cpu->reg[dstM] = cpu->valM;
}


void update_pc(CPU *cpu)
{
    /* TODO: 按 call、条件跳转、ret 或顺序执行选择下一条指令的地址。 */
    switch (cpu->icode) {
    case I_CALL:
        cpu->pc = cpu->valC;                       /* 跳到函数入口 */
        break;
    case I_JMP:
        cpu->pc = cpu->cnd ? cpu->valC : cpu->valP; /* 条件成立才跳 */
        break;
    case I_RET:
        cpu->pc = cpu->valM;                       /* 弹回返回地址 */
        break;
    default:
        cpu->pc = cpu->valP;                       /* 顺序执行 */
        break;
    }
}

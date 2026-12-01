# MISRA C:2012 compliance and deviations

> **Scope:** the core library (`src/{ccsds,tc,tm,pus,fdir,aocs,time}`), the
> dashboard formatter `src/ui`, and the headers they include. HAL, platform entry points, FreeRTOS tasks and the host
> sim are outside it.
> **Tool:** cppcheck 2.13 with its `misra` addon, run by the `static-analysis`
> CI job (OBSW-SRS-263).

This document names rules by number only. The MISRA rule texts are licensed
and are not reproduced here; the short topic after each number is a
paraphrase for orientation.

## Policy

- Every **Mandatory and Required** rule the tool checks is enforced at zero
  findings. There are no Required deviations.
- **Advisory** rules are either deviated permanently by design (section 1)
  or not enforced yet (section 2). Both are listed in
  [`tools/cppcheck-suppressions.txt`](https://github.com/lipofefeyt/openobsw/blob/main/tools/cppcheck-suppressions.txt),
  which is the only place the CI job suppresses anything.
- cppcheck's own `warning`, `style`, `performance` and `portability` checks
  are also enforced at zero.
- Any new finding fails CI. Adding a suppression needs an entry here.

## Notes on enforced rules

| Rule | How the code complies |
|---|---|
| 11.1 (function-pointer conversions) | Handlers that don't use the `respond` callback discard it with `(void)&respond;`, which converts the address of the parameter object rather than the function pointer itself |
| 14.4 (Boolean controlling expressions) | Flag and pointer tests compare explicitly: `(x & MASK) != 0U`, `p != NULL` |
| 15.6 (compound statement bodies) | Every `if`, `else`, `for` and `while` body is braced |
| 12.1 (explicit precedence) | Mixed-operator expressions are fully parenthesised, e.g. `(a < b) || (c == d)`, `(x * y) + z` |
| 13.3 (increment side effects) | Increments stand alone: `seq = ctx->msg_counter; ctx->msg_counter++;` |
| 17.7 (unused return values) | Calls whose result is deliberately ignored are cast to `(void)`. For S1 and TM reports this marks the intended best-effort behaviour: a report that does not fit the TM store is dropped, and the TC outcome does not change |

## 1. Permanent deviations (Advisory, by design)

| Rule | Topic (paraphrase) | Findings | Rationale |
|---|---|---|---|
| 15.5 | single point of exit | 179 | Argument and TC validation use early-return guard clauses. Single-exit rewrites add nesting without making the checks clearer |
| 11.5 | `void *` to object pointer | 30 | Handlers and callbacks receive their context as `void *`, the standard way to pass typed state through a generic callback without globals (OBSW-SRS-002). Each handler converts it back to its own context type |
| 18.4 | `+`/`-` pointer arithmetic | 34 | Frame and packet code addresses fields as offsets into caller buffers. Every offset is bounds-checked against the buffer length first (OBSW-SRS-031, -083, -123) |
| 19.2 | unions | 6 | `obsw_s20_value_t` holds an S20 raw 32-bit value as `u32`, `i32` or `f32`. Reinterpreting the same bits is the purpose of the type; S12 also uses it to decode and encode IEEE 754 floats on the wire |
| 11.4 | object pointer to integer | 1 | S6 region bases are `const` so read-only regions can cover flash. A write to a region granted WRITE goes through `uintptr_t` to drop `const` (`src/pus/s6.c`). Access is checked before the conversion (OBSW-SRS-123) |

## 2. Not enforced yet (Advisory)

To be brought to zero and removed from the suppressions in later trains.

| Rule | Topic (paraphrase) | Findings |
|---|---|---|
| 2.5 | unused macros | 15 |
| 8.7 | external linkage for single-unit use | 4 |
| 5.9 | unique internal identifiers | 4 |
| 13.4 | assignment result used | 3 |
| 2.3 | unused type declarations | 2 |
| 2.4 | unused tag declarations | 1 |
| 12.3 | comma operator | 1 |

Counts in both tables were measured on 2026-12-01 at `5eda10f` (v0.20 plus
#150 and #165); since v0.18 only rule 15.5 changed, from 174 to 179. They
are the findings the suppressions hide, so CI does not track them; to
re-measure, run the CI command with a suppressions file that holds only
`missingIncludeSystem`:

```bash
cppcheck --std=c11 --enable=warning,style,performance,portability \
    --addon=misra --inline-suppr --suppressions-list=only-missing-include.txt \
    --quiet -I include -I build/include \
    src/ccsds src/tc src/tm src/pus src/fdir src/aocs src/time src/ui 2>&1 \
  | grep -o 'misra-c2012-[0-9.]*' | sort | uniq -c
```

Rules 12.1 (explicit precedence) and 13.3 (increment side effects) were in
this table at v0.17 and are now enforced at zero.

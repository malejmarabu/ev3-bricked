@ armv5_sync_alias.S — __sync_* stuby -> av5_* (branch, ABI 1:1)
@ clang odmita definovat __sync_* builtiny v C; .set na externi symbol v ELF
@ zustava UND, proto tady jednoduche branch stuby (symbol je definovany lokalne).
@ Kompilace: build/%.o: src/%.S (zig cc umi .S).

.syntax unified
.arm
.globl __sync_val_compare_and_swap_1
.type __sync_val_compare_and_swap_1, %function
__sync_val_compare_and_swap_1:
    b av5_val_cas_1
.globl __sync_val_compare_and_swap_2
.type __sync_val_compare_and_swap_2, %function
__sync_val_compare_and_swap_2:
    b av5_val_cas_2
.globl __sync_val_compare_and_swap_4
.type __sync_val_compare_and_swap_4, %function
__sync_val_compare_and_swap_4:
    b av5_val_cas_4
.globl __sync_val_compare_and_swap_8
.type __sync_val_compare_and_swap_8, %function
__sync_val_compare_and_swap_8:
    b av5_val_cas_8
.globl __sync_bool_compare_and_swap_1
.type __sync_bool_compare_and_swap_1, %function
__sync_bool_compare_and_swap_1:
    b av5_bool_cas_1
.globl __sync_bool_compare_and_swap_2
.type __sync_bool_compare_and_swap_2, %function
__sync_bool_compare_and_swap_2:
    b av5_bool_cas_2
.globl __sync_bool_compare_and_swap_4
.type __sync_bool_compare_and_swap_4, %function
__sync_bool_compare_and_swap_4:
    b av5_bool_cas_4
.globl __sync_bool_compare_and_swap_8
.type __sync_bool_compare_and_swap_8, %function
__sync_bool_compare_and_swap_8:
    b av5_bool_cas_8
.globl __sync_lock_test_and_set_1
.type __sync_lock_test_and_set_1, %function
__sync_lock_test_and_set_1:
    b av5_lock_set_1
.globl __sync_lock_test_and_set_2
.type __sync_lock_test_and_set_2, %function
__sync_lock_test_and_set_2:
    b av5_lock_set_2
.globl __sync_lock_test_and_set_4
.type __sync_lock_test_and_set_4, %function
__sync_lock_test_and_set_4:
    b av5_lock_set_4
.globl __sync_lock_test_and_set_8
.type __sync_lock_test_and_set_8, %function
__sync_lock_test_and_set_8:
    b av5_lock_set_8
.globl __sync_lock_release_1
.type __sync_lock_release_1, %function
__sync_lock_release_1:
    b av5_lock_rel_1
.globl __sync_lock_release_2
.type __sync_lock_release_2, %function
__sync_lock_release_2:
    b av5_lock_rel_2
.globl __sync_lock_release_4
.type __sync_lock_release_4, %function
__sync_lock_release_4:
    b av5_lock_rel_4
.globl __sync_lock_release_8
.type __sync_lock_release_8, %function
__sync_lock_release_8:
    b av5_lock_rel_8
.globl __sync_fetch_and_add_1
.type __sync_fetch_and_add_1, %function
__sync_fetch_and_add_1:
    b av5_fadd_1
.globl __sync_fetch_and_add_2
.type __sync_fetch_and_add_2, %function
__sync_fetch_and_add_2:
    b av5_fadd_2
.globl __sync_fetch_and_add_4
.type __sync_fetch_and_add_4, %function
__sync_fetch_and_add_4:
    b av5_fadd_4
.globl __sync_fetch_and_add_8
.type __sync_fetch_and_add_8, %function
__sync_fetch_and_add_8:
    b av5_fadd_8
.globl __sync_fetch_and_sub_1
.type __sync_fetch_and_sub_1, %function
__sync_fetch_and_sub_1:
    b av5_fsub_1
.globl __sync_fetch_and_sub_2
.type __sync_fetch_and_sub_2, %function
__sync_fetch_and_sub_2:
    b av5_fsub_2
.globl __sync_fetch_and_sub_4
.type __sync_fetch_and_sub_4, %function
__sync_fetch_and_sub_4:
    b av5_fsub_4
.globl __sync_fetch_and_sub_8
.type __sync_fetch_and_sub_8, %function
__sync_fetch_and_sub_8:
    b av5_fsub_8
.globl __sync_fetch_and_and_1
.type __sync_fetch_and_and_1, %function
__sync_fetch_and_and_1:
    b av5_fand_1
.globl __sync_fetch_and_and_2
.type __sync_fetch_and_and_2, %function
__sync_fetch_and_and_2:
    b av5_fand_2
.globl __sync_fetch_and_and_4
.type __sync_fetch_and_and_4, %function
__sync_fetch_and_and_4:
    b av5_fand_4
.globl __sync_fetch_and_and_8
.type __sync_fetch_and_and_8, %function
__sync_fetch_and_and_8:
    b av5_fand_8
.globl __sync_fetch_and_or_1
.type __sync_fetch_and_or_1, %function
__sync_fetch_and_or_1:
    b av5_for_1
.globl __sync_fetch_and_or_2
.type __sync_fetch_and_or_2, %function
__sync_fetch_and_or_2:
    b av5_for_2
.globl __sync_fetch_and_or_4
.type __sync_fetch_and_or_4, %function
__sync_fetch_and_or_4:
    b av5_for_4
.globl __sync_fetch_and_or_8
.type __sync_fetch_and_or_8, %function
__sync_fetch_and_or_8:
    b av5_for_8
.globl __sync_fetch_and_xor_1
.type __sync_fetch_and_xor_1, %function
__sync_fetch_and_xor_1:
    b av5_fxor_1
.globl __sync_fetch_and_xor_2
.type __sync_fetch_and_xor_2, %function
__sync_fetch_and_xor_2:
    b av5_fxor_2
.globl __sync_fetch_and_xor_4
.type __sync_fetch_and_xor_4, %function
__sync_fetch_and_xor_4:
    b av5_fxor_4
.globl __sync_fetch_and_xor_8
.type __sync_fetch_and_xor_8, %function
__sync_fetch_and_xor_8:
    b av5_fxor_8
.globl __sync_fetch_and_nand_1
.type __sync_fetch_and_nand_1, %function
__sync_fetch_and_nand_1:
    b av5_fnand_1
.globl __sync_fetch_and_nand_2
.type __sync_fetch_and_nand_2, %function
__sync_fetch_and_nand_2:
    b av5_fnand_2
.globl __sync_fetch_and_nand_4
.type __sync_fetch_and_nand_4, %function
__sync_fetch_and_nand_4:
    b av5_fnand_4
.globl __sync_fetch_and_nand_8
.type __sync_fetch_and_nand_8, %function
__sync_fetch_and_nand_8:
    b av5_fnand_8
.globl __sync_fetch_and_umin_1
.type __sync_fetch_and_umin_1, %function
__sync_fetch_and_umin_1:
    b av5_fumin_1
.globl __sync_fetch_and_umin_2
.type __sync_fetch_and_umin_2, %function
__sync_fetch_and_umin_2:
    b av5_fumin_2
.globl __sync_fetch_and_umin_4
.type __sync_fetch_and_umin_4, %function
__sync_fetch_and_umin_4:
    b av5_fumin_4
.globl __sync_fetch_and_umin_8
.type __sync_fetch_and_umin_8, %function
__sync_fetch_and_umin_8:
    b av5_fumin_8
.globl __sync_fetch_and_umax_1
.type __sync_fetch_and_umax_1, %function
__sync_fetch_and_umax_1:
    b av5_fumax_1
.globl __sync_fetch_and_umax_2
.type __sync_fetch_and_umax_2, %function
__sync_fetch_and_umax_2:
    b av5_fumax_2
.globl __sync_fetch_and_umax_4
.type __sync_fetch_and_umax_4, %function
__sync_fetch_and_umax_4:
    b av5_fumax_4
.globl __sync_fetch_and_umax_8
.type __sync_fetch_and_umax_8, %function
__sync_fetch_and_umax_8:
    b av5_fumax_8
.globl __sync_fetch_and_min_1
.type __sync_fetch_and_min_1, %function
__sync_fetch_and_min_1:
    b av5_fmin_1
.globl __sync_fetch_and_min_2
.type __sync_fetch_and_min_2, %function
__sync_fetch_and_min_2:
    b av5_fmin_2
.globl __sync_fetch_and_min_4
.type __sync_fetch_and_min_4, %function
__sync_fetch_and_min_4:
    b av5_fmin_4
.globl __sync_fetch_and_min_8
.type __sync_fetch_and_min_8, %function
__sync_fetch_and_min_8:
    b av5_fmin_8
.globl __sync_fetch_and_max_1
.type __sync_fetch_and_max_1, %function
__sync_fetch_and_max_1:
    b av5_fmax_1
.globl __sync_fetch_and_max_2
.type __sync_fetch_and_max_2, %function
__sync_fetch_and_max_2:
    b av5_fmax_2
.globl __sync_fetch_and_max_4
.type __sync_fetch_and_max_4, %function
__sync_fetch_and_max_4:
    b av5_fmax_4
.globl __sync_fetch_and_max_8
.type __sync_fetch_and_max_8, %function
__sync_fetch_and_max_8:
    b av5_fmax_8

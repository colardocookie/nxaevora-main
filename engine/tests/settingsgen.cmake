# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 the ScarletNX contributors
# tools/settingsgen on a spec of its own, with LLVM headers written here: every setter of a bool or an integer is
# found whichever way its declaration is broken over lines (LLVM 20's headers put the name on the line after
# LLVM_C_ABI void, LLVM 19's after void on the same line), the others are left out, the passes of a pipeline get
# their toggles, and an @ID that LLVM lacks is said on stderr. Run by ctest as settingsgen, with SETTINGSGEN the
# generator and WORK a folder of its own
file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/out" "${WORK}/include/llvm-c/Transforms")
# a setting's name and an LLVM ID longer than any fixed buffer: 1100 letters (a line of generated C over 1024), and 126
# whose words and snake_case pass 192
string(REPEAT "Abcdefghij" 110 long_name)
string(REPEAT "Ab" 63 long_id)
file(WRITE "${WORK}/include/llvm-c/Transforms/PassBuilder.h" "
LLVM_C_ABI LLVMErrorRef LLVMRunPassesOnFunction(
    LLVMValueRef F, const char *Passes, LLVMTargetMachineRef TM,
    LLVMPassBuilderOptionsRef Options);
LLVM_C_ABI void
LLVMPassBuilderOptionsSetAAPipeline(LLVMPassBuilderOptionsRef Options,
                                    const char *AAPipeline);
LLVM_C_ABI void
LLVMPassBuilderOptionsSetLoopVectorization(LLVMPassBuilderOptionsRef Options,
                                           LLVMBool LoopVectorization);
void LLVMPassBuilderOptionsSetSLPVectorization(LLVMPassBuilderOptionsRef Options, LLVMBool SLPVectorization);
LLVM_C_ABI void LLVMPassBuilderOptionsSetForgetAllSCEVInLoopUnroll(
    LLVMPassBuilderOptionsRef Options, LLVMBool ForgetAllSCEVInLoopUnroll);
LLVM_C_ABI void
LLVMPassBuilderOptionsSetLicmMssaOptCap(LLVMPassBuilderOptionsRef Options,
                                        unsigned LicmMssaOptCap);
LLVM_C_ABI void
LLVMPassBuilderOptionsSetInlinerThreshold(LLVMPassBuilderOptionsRef Options,
                                          int Threshold);
/* avoid LLVMPassBuilderOptionsSetDebugLogging: a mention of a setter is not its declaration */
LLVM_C_ABI void LLVMPassBuilderOptionsSet${long_id}(LLVMPassBuilderOptionsRef Options, unsigned Cap);
")
file(WRITE "${WORK}/include/llvm-c/TargetMachine.h" "
LLVM_C_ABI void LLVMSetTargetMachineAsmVerbosity(LLVMTargetMachineRef T,
                                                 LLVMBool VerboseAsm);
LLVM_C_ABI void
LLVMSetTargetMachineGlobalISelAbort(LLVMTargetMachineRef T,
                                    LLVMGlobalISelAbortMode Mode);
LLVM_C_ABI void LLVMSetTargetMachineFastISel(LLVMTargetMachineRef T,
                                             LLVMBool Enable);
")
file(WRITE "${WORK}/pipelines.txt"
     "0 function(ee-instrument<>),always-inline,verify\n2 function<eager-inv>(sroa<modify-cfg>,instcombine<max-iterations=1;no-verify-fixpoint>),require<globals-aa>,verify\n")
file(WRITE "${WORK}/settings.txt" "
list pads alpha=Alpha beta=Beta
table g_test_ini
setting Plain
    key plain
    int 0 1
    default 0
    group Image
setting Both
    key both
    int 0 1
    default 1
    recompile
setting Two hosts
    key two_hosts
    int 0 9
    default 1
    default-if HOST_A 2
    default-if HOST_B 3
setting ${long_name}
    key long
    text 4
    help ${long_name}
setting Pad choice
    key pad_<ID>
    int 0 1
    default 0
    words Off|On
    each pads
    menu Shows one pad.
    choice 0 Pad hidden
    choice 1 Pad shown
setting Named
    key named
    int 0 2
    default 1
    words Zero|One|Two
    menu A named menu.
    choice 1 The second choice
    choice 2 The third choice
setting Menu only
    key menu_only
    int 0 1
    default 0
    words Off|On
    menu A menu-only text.
setting Choice only
    key choice_only
    text 8
    default a
    words a=A|b=B
    choice b The b choice
table g_test_llvm_ini llvm
setting @instcombine
    name Instruction combining
    help Combines instructions (instcombine)
setting @LoopVectorization
    name Loop vectorization
    help Whether the pipeline vectorizes loops
setting @InlinerThreshold
    name Inliner threshold
    help How large a function the inliner inlines
setting @NoSuchOption
    name Not in this LLVM
    help An ID this LLVM lacks, said and left out
setting @FastISel
    key llvm_fast_isel
section Test: g_test_ini
section Launch: g_test_llvm_ini/LLVM Internals    launcher
")
execute_process(COMMAND "${SETTINGSGEN}" --out "${WORK}/out" --pipelines "${WORK}/pipelines.txt"
                        --llvm-include "${WORK}/include" "${WORK}/settings.txt"
                RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
if(result)
    message(FATAL_ERROR "settingsgen ended with ${result}: ${errors}")
endif()
# an @ID this LLVM lacks is said, with its line, and is the only thing said
if(NOT errors MATCHES "^[^\n]*settings.txt:[0-9]+: @NoSuchOption is no pass of the pipelines nor an option of this LLVM's headers: left out\n$")
    message(FATAL_ERROR "settingsgen did not say @NoSuchOption is left out, or said more:\n${errors}")
endif()
file(READ "${WORK}/out/settings_llvm.c" llvm)
file(READ "${WORK}/out/snx_settings.h" header)
# a setting with two default-ifs: the first that holds, else its default, for g_settings and the table's row
file(READ "${WORK}/out/settings.c" values)
foreach(what INIT DEF)
    if(what STREQUAL INIT)
        set(text "${values}")
        set(a 2)
        set(b 3)
        set(c 1)
    else()
        file(READ "${WORK}/out/settings_test.c" text)
        set(a "\"2\"")
        set(b "\"3\"")
        set(c "\"1\"")
    endif()
    string(FIND "${text}" "#if defined(HOST_A)\n#define SETTING_${what}_two_hosts ${a}\n#elif defined(HOST_B)\n#define SETTING_${what}_two_hosts ${b}\n#else\n#define SETTING_${what}_two_hosts ${c}\n#endif" at)
    if(at LESS 0)
        message(FATAL_ERROR "SETTING_${what}_two_hosts is not HOST_A's, else HOST_B's, else the default:\n${text}")
    endif()
endforeach()
# each setter found, with its argument cast to the type the header declares, and the setting its @ID names
foreach(line "LLVMPassBuilderOptionsSetLoopVectorization(options, (LLVMBool)s->loop_vectorization)"
             "LLVMPassBuilderOptionsSetSLPVectorization(options, (LLVMBool)s->llvm_slp_vectorization)"
             "LLVMPassBuilderOptionsSetForgetAllSCEVInLoopUnroll(options, (LLVMBool)s->llvm_forget_all_scev_in_loop_unroll)"
             "LLVMPassBuilderOptionsSetLicmMssaOptCap(options, (unsigned)s->llvm_licm_mssa_opt_cap)"
             "LLVMPassBuilderOptionsSetInlinerThreshold(options, (int)s->inliner_threshold)"
             "LLVMSetTargetMachineAsmVerbosity(machine, (LLVMBool)s->llvm_asm_verbosity)"
             "LLVMSetTargetMachineFastISel(machine, (LLVMBool)s->llvm_fast_i_sel)")
    string(FIND "${llvm}" "${line}" at)
    if(at LESS 0)
        message(FATAL_ERROR "settings_llvm.c lacks \"${line}\":\n${llvm}")
    endif()
endforeach()
# a setter of a string or an enum, a function that is no setter, and a setter only mentioned: none
foreach(word AAPipeline GlobalISelAbort RunPassesOnFunction DebugLogging)
    if(llvm MATCHES "${word}")
        message(FATAL_ERROR "settings_llvm.c sets ${word}, which takes no bool or integer:\n${llvm}")
    endif()
endforeach()
# the pipelines' passes, named as they are, a toggle each: not a nested pipeline (function), nor require<>
foreach(pass instcombine sroa verify always-inline ee-instrument)
    string(FIND "${llvm}" "{\"${pass}\", offsetof(Settings, " at)
    if(at LESS 0)
        message(FATAL_ERROR "settings_llvm.c has no toggle for the pass ${pass}:\n${llvm}")
    endif()
endforeach()
if(llvm MATCHES "\"function\", offsetof|\"require\", offsetof")
    message(FATAL_ERROR "settings_llvm.c toggles a pipeline or a require<>:\n${llvm}")
endif()
# the members: the @ID's name in snake_case, else LLVM's; an int option ranges to INT_MAX, a bool to 1
foreach(member "int instruction_combining; /* llvm_pass_instcombine */" "int llvm_pass_sroa; /* llvm_pass_sroa */"
               "int inliner_threshold; /* llvm_inliner_threshold */" "int llvm_slp_vectorization; /* llvm_slp_vectorization */")
    string(FIND "${header}" "${member}" at)
    if(at LESS 0)
        message(FATAL_ERROR "snx_settings.h lacks \"${member}\":\n${header}")
    endif()
endforeach()
file(READ "${WORK}/out/settings_launch.c" launch)
file(READ "${WORK}/out/settings_test.c" runtime)
foreach(row "{\"llvm_inliner_threshold\", NULL, \"How large a function the inliner inlines\", INI_INT, 0, &g_settings.inliner_threshold, INT_MIN + 1, INT_MAX, NULL, \"Inliner threshold\", NULL, 0, 0, 0, NULL}"
            "{\"llvm_slp_vectorization\", NULL, \"LLVMPassBuilderOptionsSetSLPVectorization, LLVM's own value until it is set\", INI_INT, 0, &g_settings.llvm_slp_vectorization, 0, 1, NULL, \"LLVM SLP vectorization\", \"Off|On\", 0, 0, 0, NULL}"
            # the key an @ID gives, where snake_case of the ID would not do (fast_i_sel); its name LLVM's still
            "{\"llvm_fast_isel\", NULL, \"LLVMSetTargetMachineFastISel, LLVM's own value until it is set\", INI_INT, 0, &g_settings.llvm_fast_i_sel, 0, 1, NULL, \"LLVM fast i sel\", \"Off|On\", 0, 0, 0, NULL}")
    string(FIND "${launch}" "${row}" at)
    if(at LESS 0)
        message(FATAL_ERROR "settings_launch.c lacks the row ${row}:\n${launch}")
    endif()
endforeach()
# a game's setting the recompile takes too: its row in the game's table and in the recompiler's file's own
foreach(file launch runtime)
    string(FIND "${${file}}" "{\"both\", \"1\", NULL, INI_INT, 0, &g_settings.both, 0, 1, NULL, \"Both\"" at)
    if(at LESS 0)
        message(FATAL_ERROR "the ${file} file lacks the row of both:\n${${file}}")
    endif()
endforeach()
# a group line is the row's card title; a setting with none has NULL
string(FIND "${runtime}" "{\"plain\", \"0\", NULL, INI_INT, 0, &g_settings.plain, 0, 1, NULL, \"Plain\", NULL, 0, 0, 0, \"Image\"}" at)
if(at LESS 0)
    message(FATAL_ERROR "settings_test.c lacks the group title of plain:\n${runtime}")
endif()
string(FIND "${launch}" "const IniOpt g_recompile_game_ini[] = {\n    {\"both\"" at)
if(at LESS 0)
    message(FATAL_ERROR "settings_launch.c has no g_recompile_game_ini with both:\n${launch}")
endif()
# the long ones, whole: the member of the 1100-letter name (its words joined by _), the long setter's key and name
string(REPEAT "abcdefghij_" 110 long_member)
string(REGEX REPLACE "_$" "" long_member "${long_member}")
string(REPEAT "ab_" 63 long_key)
string(REGEX REPLACE "_$" "" long_key "${long_key}")
string(REPEAT "ab " 63 long_words)
string(REGEX REPLACE " $" "" long_words "${long_words}")
foreach(line "char ${long_member}[4]; /* long */"
             "int llvm_${long_key}; /* llvm_${long_key} */")
    string(FIND "${header}" "${line}" at)
    if(at LESS 0)
        message(FATAL_ERROR "snx_settings.h lacks the long \"${line}\":\n${header}")
    endif()
endforeach()
foreach(line "LLVMPassBuilderOptionsSet${long_id}(options, (unsigned)s->llvm_${long_key})")
    string(FIND "${llvm}" "${line}" at)
    if(at LESS 0)
        message(FATAL_ERROR "settings_llvm.c lacks the long \"${line}\":\n${llvm}")
    endif()
endforeach()
foreach(line "{\"llvm_${long_key}\", NULL, \"LLVMPassBuilderOptionsSet${long_id}, LLVM's own value until it is set\", INI_INT, 0, &g_settings.llvm_${long_key}, 0, INT_MAX, NULL, \"LLVM ${long_words}\", NULL, 0, 0, 0, NULL}"
             "{\"long\", \"\", \"${long_name}\", INI_TEXT, 0, g_settings.${long_member}, 0, 0, NULL, \"${long_name}\", NULL, 0, 0, sizeof g_settings.${long_member}, NULL}")
    string(FIND "${launch};${runtime}" "${line}" at)
    if(at LESS 0)
        message(FATAL_ERROR "the tables lack the long row ${line}:\n${launch}\n${runtime}")
    endif()
endforeach()
if(header MATCHES "no_such_option|not_in_this_llvm")
    message(FATAL_ERROR "snx_settings.h has a member for @NoSuchOption, which this LLVM lacks:\n${header}")
endif()
# the engine menu's short texts: a menu and choice line reach settings_menu.c, an each setting has an entry for
# each instance with its own key, and a setting with neither line has no entry
file(READ "${WORK}/out/settings_menu.c" menu)
foreach(line "{\"pad_alpha\", \"Shows one pad.\", g_menu_choices_4, 2}"
             "{\"pad_beta\", \"Shows one pad.\", g_menu_choices_4, 2}"
             "{\"named\", \"A named menu.\", g_menu_choices_5, 2}"
             "{\"menu_only\", \"A menu-only text.\", NULL, 0}"
             "{\"choice_only\", NULL, g_menu_choices_7, 1}"
             "const int g_ini_menu_texts_count = 5;")
    string(FIND "${menu}" "${line}" at)
    if(at LESS 0)
        message(FATAL_ERROR "settings_menu.c lacks \"${line}\":\n${menu}")
    endif()
endforeach()
foreach(line "{\"plain\"" "{\"long\"" "{\"both\"")
    string(FIND "${menu}" "${line}" at)
    if(at GREATER -1)
        message(FATAL_ERROR "settings_menu.c has an entry for a setting without menu or choice lines: ${line}")
    endif()
endforeach()

# one error case for each bad menu or choice line, with its line number in the message
function(settingsgen_error name line content)
    set(spec "${WORK}/bad_${name}.txt")
    file(WRITE "${spec}" "${content}")
    set(out "${WORK}/bad_out_${name}")
    file(MAKE_DIRECTORY "${out}")
    execute_process(COMMAND "${SETTINGSGEN}" --out "${out}" "${spec}"
                    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors)
    if(result EQUAL 0)
        message(FATAL_ERROR "settingsgen took bad_${name}.txt:\n${content}")
    endif()
    string(FIND "${errors}" "bad_${name}.txt:${line}: " at)
    if(at LESS 0)
        message(FATAL_ERROR "settingsgen's error for bad_${name}.txt lacks line ${line}:\n${errors}")
    endif()
endfunction()
settingsgen_error(second_menu 8
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 2\n    default 0\n    words Off|On|Two\n    menu first\n    menu second\n")
settingsgen_error(empty_menu 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    menu\n")
settingsgen_error(empty_choice 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    choice 0\n")
settingsgen_error(duplicate_choice 8
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    choice 0 A\n    choice 0 B\n")
settingsgen_error(choice_no_words 6
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    choice 0 A\n")
settingsgen_error(choice_not_int 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 2\n    default 0\n    words Off|On|Two\n    choice x A\n")
settingsgen_error(choice_out_of_range 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 2\n    default 0\n    words Off|On|Two\n    choice 3 A\n")
settingsgen_error(choice_below_range 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 1 3\n    default 1\n    words One|Two|Three\n    choice 0 A\n")
settingsgen_error(choice_before_words 6
    "table g_bad_ini\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    choice 5 A\n    words Off|On\n")
settingsgen_error(choice_float 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    float 0.0 1.0\n    default 0\n    words Off|On\n    choice 0 A\n")
settingsgen_error(text_choice_not_in_words 7
    "table g_bad_ini\nsetting Bad\n    key bad\n    text 8\n    default a\n    words a=A|b=B\n    choice c C\n")
settingsgen_error(repeat_menu 8
    "table g_bad_ini\nrepeat 2\nsetting Bad\n    key bad_<N>\n    int 0 1\n    default 0\n    words Off|On\n    menu A menu.\nend\n")
settingsgen_error(repeat_choice 8
    "table g_bad_ini\nrepeat 2\nsetting Bad\n    key bad_<N>\n    int 0 1\n    default 0\n    words Off|On\n    choice 0 A\nend\n")
settingsgen_error(llvm_menu 7
    "table g_bad_ini llvm\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    menu A menu.\n")
settingsgen_error(llvm_choice 7
    "table g_bad_ini llvm\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    choice 0 A\n")
settingsgen_error(launcher_menu 7
    "table g_bad_ini launcher\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    menu A menu.\n")
settingsgen_error(launcher_choice 7
    "table g_bad_ini launcher\nsetting Bad\n    key bad\n    int 0 1\n    default 0\n    words Off|On\n    choice 0 A\n")

/*
 * BASIC's errors: the codes, their messages, and raising one.
 *
 * Messages use FreeBASIC's wording (its compiler's messages for errors
 * found before a program runs, its run-time errors for the others), in
 * capitals and printed in the C64's shape by whoever reports them:
 * "?SYNTAX ERROR IN GUESS.BAS LINE 12" (docs/basic.md, "Errors"). Where
 * FreeBASIC has no message of its own, SIXTYFOUR OS adds one.
 *
 * Raising works like an exception: the code that starts a piece of work
 * (checking a program, running a line) calls basic_setjmp on a
 * basic_error_t; anything below it that finds an error calls basic_raise,
 * which jumps straight back there with the code and line filled in.
 *
 *     basic_error_t err;
 *     if (basic_setjmp(&err.jump) != 0) {
 *         report(err.code, err.line);
 *     } else {
 *         ... work that may call basic_raise(&err, ...) ...
 *     }
 */
#ifndef SIXTYFOUR_BASIC_ERRORS_H
#define SIXTYFOUR_BASIC_ERRORS_H

#include <stdint.h>
#include "basic/jump.h"

/* Every error: its code's name, its message without "?" and " ERROR", and
 * the number ERR gives for it (docs/basic.md, "Errors"): FreeBASIC's own,
 * 1000 and up for SIXTYFOUR OS's, 0 for errors found before a program
 * runs, which have none. First FreeBASIC's compiler messages, then its
 * run-time errors, then SIXTYFOUR OS's own. New errors go at the end; the
 * numbers never change. */
#define BASIC_ERRORS(X)                                                                            \
    X(SYNTAX, "SYNTAX", 0)                                                                         \
    X(VARIABLE_NOT_DECLARED, "VARIABLE NOT DECLARED", 0)                                           \
    X(TYPE_MISMATCH, "TYPE MISMATCH", 0)                                                           \
    X(DUPLICATED_DEFINITION, "DUPLICATED DEFINITION", 0)                                           \
    X(ARGUMENT_COUNT_MISMATCH, "ARGUMENT COUNT MISMATCH", 0)                                       \
    X(UNDEFINED_LABEL, "UNDEFINED LABEL", 0)                                                       \
    X(BRANCH_OUTSIDE_PROCEDURE, "BRANCHING TO OTHER FUNCTIONS OR TO MODULE-LEVEL", 0)              \
    X(BRANCH_CROSSING, "BRANCH CROSSING LOCAL ARRAY, VAR-LEN STRING OR OBJECT DEFINITION", 0)      \
    X(CANNOT_MODIFY_CONSTANT, "CANNOT MODIFY A CONSTANT", 0)                                       \
    X(ARRAY_INDEX_EXPECTED, "ARRAY ACCESS, INDEX EXPECTED", 0)                                     \
    X(WRONG_NUMBER_OF_DIMENSIONS, "WRONG NUMBER OF DIMENSIONS", 1019)                              \
    X(ILLEGAL_OUTSIDE_FOR, "ILLEGAL OUTSIDE A FOR COMPOUND STATEMENT", 0)                          \
    X(ILLEGAL_OUTSIDE_DO, "ILLEGAL OUTSIDE A DO COMPOUND STATEMENT", 0)                            \
    X(ILLEGAL_OUTSIDE_WHILE, "ILLEGAL OUTSIDE A WHILE COMPOUND STATEMENT", 0)                      \
    X(ILLEGAL_OUTSIDE_SUB, "ILLEGAL OUTSIDE A SUB BLOCK", 0)                                       \
    X(ILLEGAL_OUTSIDE_FUNCTION, "ILLEGAL OUTSIDE A FUNCTION BLOCK", 0)                             \
    X(ILLEGAL_OUTSIDE_PROCEDURE,                                                                   \
      "ILLEGAL OUTSIDE A CONSTRUCTOR, DESTRUCTOR, FUNCTION, OPERATOR, PROPERTY OR SUB BLOCK", 0)   \
    X(NEXT_WITHOUT_FOR, "NEXT WITHOUT FOR", 0)                                                     \
    X(EXPECTED_NEXT, "EXPECTED 'NEXT'", 0)                                                         \
    X(LOOP_WITHOUT_DO, "LOOP WITHOUT DO", 0)                                                       \
    X(EXPECTED_LOOP, "EXPECTED 'LOOP'", 0)                                                         \
    X(WEND_WITHOUT_WHILE, "WEND WITHOUT WHILE", 0)                                                 \
    X(EXPECTED_WEND, "EXPECTED 'WEND'", 0)                                                         \
    X(END_IF_WITHOUT_IF, "END IF WITHOUT IF", 0)                                                   \
    X(CASE_WITHOUT_SELECT, "CASE WITHOUT SELECT", 0)                                               \
    X(ILLEGAL_END, "ILLEGAL 'END'", 0)                                                             \
    X(END_PROCEDURE_WITHOUT_PROCEDURE, "END SUB OR FUNCTION WITHOUT SUB OR FUNCTION", 0)           \
    X(STATEMENT_BEFORE_CASE, "STATEMENT IN BETWEEN SELECT AND FIRST CASE", 0)                      \
    X(ELSE_WITHOUT_IF, "ELSE WITHOUT IF", 0)                                                       \
    X(EXPECTED_END_IF, "EXPECTED 'END IF'", 0)                                                     \
    X(END_SELECT_WITHOUT_SELECT, "END SELECT WITHOUT SELECT", 0)                                   \
    X(EXPECTED_END_SELECT, "EXPECTED 'END SELECT'", 0)                                             \
    X(EXPECTED_END_SUB, "EXPECTED 'END SUB'", 0)                                                   \
    X(EXPECTED_END_FUNCTION, "EXPECTED 'END FUNCTION'", 0)                                         \
    X(DIVISION_BY_ZERO, "DIVISION BY ZERO", 1000)                                                  \
    X(ILLEGAL_FUNCTION_CALL, "ILLEGAL FUNCTION CALL", 1)                                           \
    X(OUT_OF_MEMORY, "OUT OF MEMORY", 4)                                                           \
    X(OUT_OF_BOUNDS_ARRAY_ACCESS, "OUT OF BOUNDS ARRAY ACCESS", 6)                                 \
    X(FILE_NOT_FOUND, "FILE NOT FOUND", 2)                                                         \
    X(END_OF_FILE, "END OF FILE", 17)                                                              \
    X(BLOCK_NOT_ALLOWED_AT_READY, "BLOCK NOT ALLOWED AT READY", 0)                                 \
    X(OVERFLOW, "OVERFLOW", 1001)                                                                  \
    X(NO_PROGRAM, "NO PROGRAM", 1003)                                                              \
    X(PATH_NOT_FOUND, "PATH NOT FOUND", 1005)                                                      \
    X(DISK, "DISK", 1006)                                                                          \
    X(DRIVE_NOT_READY, "DRIVE NOT READY", 1007)                                                    \
    X(FILE_TYPE_MISMATCH, "FILE TYPE MISMATCH", 1008)                                              \
    X(TOO_MANY_FILES, "TOO MANY FILES", 1009)                                                      \
    X(BAD_FILE_NUMBER, "BAD FILE NUMBER", 1010)                                                    \
    X(FILE_ALREADY_OPEN, "FILE ALREADY OPEN", 1011)                                                \
    X(BREAK, "BREAK", 1004)                                                                        \
    X(BAD_FILE_MODE, "BAD FILE MODE", 1012)                                                        \
    X(FILE_ALREADY_EXISTS, "FILE ALREADY EXISTS", 1013)                                            \
    X(DISK_FULL, "DISK FULL", 1014)                                                                \
    X(BAD_FILE_NAME, "BAD FILE NAME", 1015)                                                        \
    X(DIRECTORY_NOT_EMPTY, "DIRECTORY NOT EMPTY", 1016)                                            \
    X(DIRECTORY_IN_USE, "DIRECTORY IN USE", 1017)                                                  \
    X(FILE_IS_READ_ONLY, "FILE IS READ-ONLY", 1018)                                                \
    X(FILE_IO, "FILE I/O", 3)                                                                      \
    X(ILLEGAL_RESUME, "ILLEGAL RESUME", 5)                                                         \
    X(NULL_POINTER_ACCESS, "NULL POINTER ACCESS", 7)                                               \
    X(ILLEGAL_ADDRESS, "ILLEGAL ADDRESS", 1020)                                                    \
    X(NO_PRIVILEGES, "NO PRIVILEGES", 8)                                                           \
    X(SIGNAL_INTERRUPTED, "\"INTERRUPTED\" SIGNAL", 9)                                             \
    X(SIGNAL_ILLEGAL_INSTRUCTION, "\"ILLEGAL INSTRUCTION\" SIGNAL", 10)                            \
    X(SIGNAL_FLOATING_POINT, "\"FLOATING POINT ERROR\" SIGNAL", 11)                                \
    X(SIGNAL_SEGMENTATION, "\"SEGMENTATION VIOLATION\" SIGNAL", 12)                                \
    X(SIGNAL_TERMINATION, "\"TERMINATION REQUEST\" SIGNAL", 13)                                    \
    X(SIGNAL_ABNORMAL, "\"ABNORMAL TERMINATION\" SIGNAL", 14)                                      \
    X(SIGNAL_QUIT, "\"QUIT REQUEST\" SIGNAL", 15)                                                  \
    X(RETURN_WITHOUT_GOSUB, "RETURN WITHOUT GOSUB", 16)                                            \
    X(NUMBERED, "", 0)                                                                             \
    X(EXPECTED_END_TYPE, "EXPECTED 'END TYPE' OR 'END UNION'", 0)                                  \
    X(EXPECTED_END_ENUM, "EXPECTED 'END ENUM'", 0)                                                 \
    X(ELEMENT_NOT_DEFINED, "ELEMENT NOT DEFINED", 0)                                               \
    X(RECURSIVE_TYPE, "RECURSIVE TYPE NOT ALLOWED", 0)                                             \
    X(EXPECTED_CONSTANT, "EXPECTED CONSTANT", 0)                                                   \
    X(END_WITH_WITHOUT_WITH, "END WITH WITHOUT WITH", 0)                                           \
    X(EXPECTED_END_WITH, "EXPECTED 'END WITH'", 0)                                                 \
    X(TOO_MANY_EXPRESSIONS, "TOO MANY EXPRESSIONS", 0)                                             \
    X(EXPECTED_CLOSING_BRACE, "EXPECTED '}'", 0)                                                   \
    X(EXPECTED_OPENING_BRACE, "EXPECTED '{'", 0)                                                   \
    X(EXPECTED_OPENING_PARENTHESIS, "EXPECTED '('", 0)                                             \
    X(VAR_LEN_ARRAY_INITIALIZED, "VAR-LEN ARRAYS CANNOT BE INITIALIZED", 0)                        \
    X(EXPECTED_ARRAY, "EXPECTED ARRAY", 0)                                                         \
    X(INVALID_DATA_TYPES, "INVALID DATA TYPES", 0)                                                 \
    X(NO_MATCHING_OVERLOAD, "NO MATCHING OVERLOADED FUNCTION", 0)                                  \
    X(EMPTY_TYPE, "AN ENUM, TYPE OR UNION CANNOT BE EMPTY", 0)                                     \
    X(ELEMENTS_NOT_EMPTY, "ELEMENTS MUST BE EMPTY FOR STRINGS AND ARRAYS", 0)                      \
    X(STRING_IN_UNION, "VAR-LEN STRINGS CANNOT BE PART OF UNION'S OR NESTED TYPE'S", 0)            \
    X(DYNAMIC_ARRAY_IN_UNION, "DYNAMIC ARRAYS CANNOT BE PART OF UNION'S OR NESTED TYPE'S", 0)      \
    X(CONSTRUCTOR_IN_UNION, "FIELDS WITH CONSTRUCTORS CANNOT BE PART OF UNION'S OR NESTED TYPE'S", \
      0)                                                                                           \
    X(DECLARATION_OUTSIDE_CLASS, "DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR CLASS", 0)         \
    X(AMBIGUOUS_OVERLOAD, "AMBIGUOUS CALL TO OVERLOADED FUNCTION", 0)                              \
    X(UNDEFINED_REFERENCE, "UNDEFINED REFERENCE", 0)                                               \
    X(EXPECTED_END_OF_LINE, "EXPECTED END-OF-LINE", 0)                                             \
    X(EXPECTED_EQUAL, "EXPECTED '='", 0)                                                           \
    X(EXPECTED_THEN, "EXPECTED 'THEN'", 0)                                                         \
    X(EXPECTED_TO, "EXPECTED 'TO'", 0)                                                             \
    X(EXPECTED_COMMA, "EXPECTED ','", 0)                                                           \
    X(EXPECTED_COMMA_OR_SEMICOLON, "EXPECTED ',' OR ';'", 0)                                       \
    X(EXPECTED_GREATER, "EXPECTED '>'", 0)                                                         \
    X(INVALID_SIZE, "INVALID SIZE", 0)                                                             \
    X(INVALID_BITFIELD, "INVALID BITFIELD", 0)                                                     \
    X(ARRAY_NOT_DIMENSIONED, "ARRAY NOT DIMENSIONED", 0)                                           \
    X(EXPECTED_SCALAR_COUNTER, "EXPECTED SCALAR COUNTER", 0)                                       \
    X(REPARSE, "REPARSE", 0)                                                                       \
    X(END_SCOPE_WITHOUT_SCOPE, "END SCOPE WITHOUT SCOPE", 0)                                       \
    X(EXPECTED_END_SCOPE, "EXPECTED 'END SCOPE'", 0)                                               \
    X(EXPECTED_END_CONSTRUCTOR, "EXPECTED 'END CONSTRUCTOR'", 0)                                   \
    X(EXPECTED_END_DESTRUCTOR, "EXPECTED 'END DESTRUCTOR'", 0)                                     \
    X(DESTRUCTOR_PARAMETERS, "A DESTRUCTOR SHOULD NOT HAVE ANY PARAMETERS", 0)                     \
    X(NO_DEFAULT_CONSTRUCTOR, "TYPE OR CLASS HAS NO DEFAULT CONSTRUCTOR", 0)                       \
    X(ILLEGAL_OUTSIDE_CONSTRUCTOR, "ILLEGAL OUTSIDE A CONSTRUCTOR BLOCK", 0)                       \
    X(ILLEGAL_OUTSIDE_DESTRUCTOR, "ILLEGAL OUTSIDE A DESTRUCTOR BLOCK", 0)                         \
    X(INVALID_ASSIGNMENT, "INVALID ASSIGNMENT/CONVERSION", 0)                                      \
    X(EXPECTED_CLASS_IDENTIFIER, "EXPECTED CLASS OR UDT IDENTIFIER", 0)                            \
    X(KEYWORD_FIELDS_IN_CLASS,                                                                     \
      "FIELDS CANNOT BE NAMED AS KEYWORDS IN TYPE'S THAT CONTAIN MEMBER FUNCTIONS OR IN CLASS'ES", \
      0)                                                                                           \
    X(EXPECTED_END_PROPERTY, "EXPECTED 'END PROPERTY'", 0)                                         \
    X(PROPERTY_GET_PARAMETERS, "PROPERTY GET SHOULD HAVE NO PARAMETER, OR JUST ONE IF INDEXED", 0) \
    X(PROPERTY_SET_PARAMETERS, "PROPERTY SET SHOULD HAVE ONE PARAMETER, OR JUST TWO IF INDEXED",   \
      0)                                                                                           \
    X(EXPECTED_PROPERTY, "EXPECTED 'PROPERTY'", 0)                                                 \
    X(ILLEGAL_OUTSIDE_PROPERTY, "ILLEGAL OUTSIDE A PROPERTY BLOCK", 0)                             \
    X(NO_GET, "PROPERTY HAS NO GET METHOD/ACCESSOR", 0)                                            \
    X(NO_SET, "PROPERTY HAS NO SET METHOD/ACCESSOR", 0)                                            \
    X(NO_INDEXED_GET, "PROPERTY HAS NO INDEXED GET METHOD/ACCESSOR", 0)                            \
    X(NO_INDEXED_SET, "PROPERTY HAS NO INDEXED SET METHOD/ACCESSOR", 0)                            \
    X(EXPECTED_EXPRESSION, "EXPECTED EXPRESSION", 0)                                               \
    X(EXPECTED_POINTER, "EXPECTED POINTER", 0)                                                     \
    X(INVALID_CHARACTER, "INVALID CHARACTER", 0)                                                   \
    X(ONLY_VALID_IN_LANG, "ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB", 0)                     \
    X(ONLY_VALID_IN_FBLITE, "ONLY VALID IN -LANG FBLITE OR QB", 0)                                 \
    X(EXPECTED_IDENTIFIER, "EXPECTED IDENTIFIER", 0)                                               \
    X(EXPECTED_CLOSING_PARENTHESIS, "EXPECTED ')'", 0)                                             \
    X(RETURN_TYPE_MISMATCH, "RETURN TYPE HERE DOES NOT MATCH DECLARE PROTOTYPE", 0)                \
    X(CALLING_CONVENTION_MISMATCH, "CALLING CONVENTION DOES NOT MATCH DECLARE PROTOTYPE", 0)       \
    X(ALIAS_MISMATCH, "ALIAS NAME HERE DOES NOT MATCH ALIAS GIVEN IN DECLARE PROTOTYPE", 0)        \
    X(EMPTY_ALIAS, "ALIAS NAME STRING IS EMPTY", 0)                                                \
    X(EMPTY_LIB, "LIB NAME STRING IS EMPTY", 0)                                                    \
    X(UNSUPPORTED_GCC, "UNSUPPORTED STATEMENT IN -GEN GCC MODE", 0)                                \
    X(DEFAULT_TYPES,                                                                               \
      "DEFAULT TYPES OR SUFFIXES ARE ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB", 0)           \
    X(UNDEFINED_SYMBOL, "UNDEFINED SYMBOL", 0)                                                     \
    X(ILLEGAL_INSIDE_FUNCTIONS, "ILLEGAL INSIDE FUNCTIONS", 0)                                     \
    X(ILLEGAL_INSIDE_COMPOUND, "ILLEGAL INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK", 0)           \
    X(EXPECTED_END_OPERATOR, "EXPECTED 'END OPERATOR'", 0)                                         \
    X(EXPECTED_RESULT_TYPE, "EXPECTED EXPLICIT RESULT TYPE", 0)                                    \
    X(EXPECTED_OPERATOR, "EXPECTED OPERATOR", 0)                                                   \
    X(ILLEGAL_OUTSIDE_OPERATOR, "ILLEGAL OUTSIDE AN OPERATOR BLOCK", 0)                            \
    X(OPERATOR_MUST_BE_MEMBER, "OPERATOR MUST BE A MEMBER FUNCTION", 0)                            \
    X(OPERATOR_CANNOT_BE_MEMBER, "OPERATOR CANNOT BE A MEMBER FUNCTION", 0)                        \
    X(NEED_UDT_PARAMETER, "AT LEAST ONE PARAMETER MUST BE A USER-DEFINED TYPE", 0)                 \
    X(SAME_PARAMETER_AND_RESULT, "PARAMETER AND RESULT CAN'T BE OF THE SAME TYPE", 0)              \
    X(INVALID_RESULT_TYPE, "INVALID RESULT TYPE FOR THIS OPERATOR", 0)                             \
    X(PARAMETER_NOT_PARENT,                                                                        \
      "INVALID PARAMETER TYPE, IT MUST BE THE SAME AS THE PARENT TYPE/CLASS", 0)                   \
    X(CLONING_BYVAL,                                                                               \
      "CLONING OPERATORS (LET, COPY CONSTRUCTORS) CAN'T TAKE A BYVAL ARG OF THE PARENT'S TYPE", 0) \
    X(INVALID_ARRAY_INDEX, "INVALID ARRAY INDEX", 0)                                               \
    X(MISSING_LET, "MISSING OVERLOADED OPERATOR: LET", 0)                                          \
    X(MISSING_FOR, "MISSING OVERLOADED OPERATOR: FOR", 0)                                          \
    X(MISSING_FOR_STEP, "MISSING OVERLOADED OPERATOR: FOR (WITH STEP)", 0)                         \
    X(MISSING_FOR_NO_STEP, "MISSING OVERLOADED OPERATOR: FOR (WITHOUT STEP)", 0)                   \
    X(MISSING_STEP, "MISSING OVERLOADED OPERATOR: STEP", 0)                                        \
    X(MISSING_STEP_STEP, "MISSING OVERLOADED OPERATOR: STEP (WITH STEP)", 0)                       \
    X(MISSING_STEP_NO_STEP, "MISSING OVERLOADED OPERATOR: STEP (WITHOUT STEP)", 0)                 \
    X(EXPECTED_RELATIONAL, "EXPECTED RELATIONAL OPERATOR ( =, >, <, <>, <=, >= )", 0)              \
    X(MISSING_NEXT, "MISSING OVERLOADED OPERATOR: NEXT", 0)                                        \
    X(MISSING_NEXT_STEP, "MISSING OVERLOADED OPERATOR: NEXT (WITH STEP)", 0)                       \
    X(MISSING_NEXT_NO_STEP, "MISSING OVERLOADED OPERATOR: NEXT (WITHOUT STEP)", 0)                 \
    X(FOR_NEXT_MISMATCH, "FOR/NEXT VARIABLE NAME MISMATCH", 0)                                     \
    X(EXPECTED_COLON, "EXPECTED ':'", 0)                                                           \
    X(ILLEGAL_MEMBER_ACCESS, "ILLEGAL MEMBER ACCESS", 0)                                           \
    X(NO_ACCESS_TO_DEFAULT_CONSTRUCTOR, "THE DEFAULT CONSTRUCTOR HAS NO PUBLIC ACCESS", 0)         \
    X(NO_ACCESS_TO_CONSTRUCTOR, "CONSTRUCTOR HAS NO PUBLIC ACCESS", 0)                             \
    X(NO_ACCESS_TO_DESTRUCTOR, "DESTRUCTOR HAS NO PUBLIC ACCESS", 0)                               \
    X(MEMBER_CANNOT_BE_STATIC, "MEMBER CANNOT BE STATIC", 0)                                       \
    X(OPERATOR_CANNOT_BE_STATIC, "THIS OPERATOR CANNOT BE STATIC", 0)                              \
    X(STATIC_NON_MEMBER, "STATIC USED ON NON-MEMBER PROCEDURE", 0)                                 \
    X(STATIC_NOT_IN_DECLARE, "STATIC USED HERE, BUT NOT THE IN THE DECLARE STATEMENT", 0)          \
    X(MEMBER_NOT_STATIC, "MEMBER ISN'T STATIC", 0)                                                 \
    X(ONLY_STATIC_MEMBERS,                                                                         \
      "ONLY STATIC MEMBERS CAN BE ACCESSED FROM STATIC FUNCTIONS AND PARAMETER INITIALIZERS", 0)   \
    X(DECLARATION_OUTSIDE_NAMESPACE, "DECLARATION OUTSIDE THE ORIGINAL NAMESPACE", 0)              \
    X(EXTERN_BOUNDS_MISMATCH, "ARRAY BOUNDARIES DO NOT MATCH THE ORIGINAL EXTERN DECLARATION", 0)  \
    X(EXPECTED_VAR_LEN_ARRAY, "EXPECTED VAR-LEN ARRAY", 0)                                         \
    X(EXTERN_INITIALIZED, "EXTERN OR COMMON VARIABLES CANNOT BE INITIALIZED", 0)                   \
    X(VAR_LEN_STRING_INITIALIZED, "VAR-LEN STRINGS CANNOT BE INITIALIZED", 0)                      \
    X(RESULT_OUTSIDE_FUNCTION, "FUNCTION RESULT ASSIGNMENT OUTSIDE OF THE FUNCTION", 0)            \
    X(EXPECTED_CLASS_TYPE,                                                                         \
      "NOT EXTENDING A TYPE/UNION (A TYPE/UNION CAN ONLY EXTEND OTHER TYPES/UNIONS)", 0)           \
    X(ILLEGAL_OUTSIDE_METHOD, "ILLEGAL OUTSIDE A CLASS, TYPE OR UNION METHOD", 0)                  \
    X(CLASS_NOT_DERIVED, "CLASS, TYPE OR UNION NOT DERIVED", 0)                                    \
    X(NO_RTTI, "SYMBOL TYPE HAS NO RUN-TIME TYPE INFO (RTTI)", 0)                                  \
    X(TYPES_NOT_RELATED, "TYPES HAVE NO HIERARCHICAL RELATION", 0)                                 \
    X(EXPECTED_UDT_TYPE, "EXPECTED A CLASS, TYPE OR UNION SYMBOL TYPE", 0)                         \
    X(ABSTRACT_UNIMPLEMENTED, "UDT HAS UNIMPLEMENTED ABSTRACT METHODS", 0)                         \
    X(CALL_TO_ABSTRACT, "NON-VIRTUAL CALL TO ABSTRACT METHOD", 0)                                  \
    X(BASE_INIT_NOT_FIRST, "BASE() INITIALIZER NOT AT TOP OF CONSTRUCTOR", 0)                      \
    X(CHAIN_NOT_FIRST, "CONSTRUCTOR() CHAIN CALL NOT AT TOP OF CONSTRUCTOR", 0)                    \
    X(NEED_DEFAULT_CONSTRUCTOR,                                                                    \
      "MISSING DEFAULT CONSTRUCTOR IMPLEMENTATION (BASE UDT WITHOUT DEFAULT CONSTRUCTOR REQUIRES " \
      "MANUAL INITIALIZATION)",                                                                    \
      0)                                                                                           \
    X(NEED_COPY_CONSTRUCTOR,                                                                       \
      "MISSING UDT.CONSTRUCTOR(BYREF AS CONST UDT) IMPLEMENTATION (BASE UDT WITHOUT DEFAULT "      \
      "CONSTRUCTOR REQUIRES MANUAL INITIALIZATION)",                                               \
      0)                                                                                           \
    X(NO_ACCESS_TO_BASE_DEFAULT_CONSTRUCTOR, "ACCESSING BASE UDT'S PRIVATE DEFAULT CONSTRUCTOR",   \
      0)                                                                                           \
    X(NO_ACCESS_TO_BASE_DESTRUCTOR, "ACCESSING BASE UDT'S PRIVATE DESTRUCTOR", 0)                  \
    X(ILLEGAL_NON_STATIC_ACCESS, "ILLEGAL NON-STATIC MEMBER ACCESS", 0)                            \
    X(ABSTRACT_CONSTRUCTOR, "CONSTRUCTOR DECLARED ABSTRACT", 0)                                    \
    X(VIRTUAL_CONSTRUCTOR, "CONSTRUCTOR DECLARED VIRTUAL", 0)                                      \
    X(ABSTRACT_DESTRUCTOR, "DESTRUCTOR DECLARED ABSTRACT", 0)                                      \
    X(VIRTUAL_NOT_IN_DECLARE, "VIRTUAL USED HERE, BUT NOT THE IN THE DECLARE STATEMENT", 0)        \
    X(ABSTRACT_NOT_IN_DECLARE, "ABSTRACT USED HERE, BUT NOT THE IN THE DECLARE STATEMENT", 0)      \
    X(VIRTUAL_WITHOUT_RTTI, "METHOD DECLARED VIRTUAL, BUT UDT DOES NOT EXTEND OBJECT", 0)          \
    X(ABSTRACT_WITHOUT_RTTI, "METHOD DECLARED ABSTRACT, BUT UDT DOES NOT EXTEND OBJECT", 0)        \
    X(OVERRIDING_NOTHING, "NOT OVERRIDING ANY VIRTUAL METHOD", 0)                                  \
    X(ABSTRACT_BODY, "IMPLEMENTED BODY FOR AN ABSTRACT METHOD", 0)                                 \
    X(OVERRIDE_RESULT_DIFFERS, "OVERRIDE HAS DIFFERENT RETURN TYPE THAN OVERRIDDEN METHOD", 0)     \
    X(OVERRIDE_PARAMETERS_DIFFER, "OVERRIDE HAS DIFFERENT PARAMETERS THAN OVERRIDDEN METHOD", 0)   \
    X(ABSTRACT_NON_MEMBER, "ABSTRACT USED ON NON-MEMBER PROCEDURE", 0)                             \
    X(VIRTUAL_NON_MEMBER, "VIRTUAL USED ON NON-MEMBER PROCEDURE", 0)                               \
    X(EXPECTED_PERIOD, "EXPECTED PERIOD ('.')", 0)                                                 \
    X(ARRAY_OUT_OF_BOUNDS, "ARRAY OUT-OF-BOUNDS", 0)                                               \
    X(EXPECTED_SEMICOLON, "EXPECTED ';'", 0)                                                       \
    X(EXPECTED_FILE_NUMBER, "EXPECTED FILE NUMBER EXPRESSION", 0)                                  \
    X(ILLEGAL_SPECIFICATION, "ILLEGAL SPECIFICATION", 0)                                           \
    X(PARAMETER_NOT_OPTIONAL, "PARAMETER CANNOT BE OPTIONAL", 0)                                   \
    X(LOCAL_REFERENCED, "LOCAL SYMBOLS CAN'T BE REFERENCED", 0)                                    \
    X(BYREF_FIXED_STRING, "FIXED-LENGTH STRING COMBINED WITH BYREF (NOT SUPPORTED)", 0)            \
    X(FIXED_STRING_RESULT, "FIXED-LEN STRINGS CANNOT BE RETURNED FROM FUNCTIONS", 0)               \
    X(NOT_A_TYPE, "SYMBOL NOT A CLASS, ENUM, TYPE OR UNION TYPE", 0)                               \
    X(AMBIGUOUS_SYMBOL, "AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE RESOLUTION REQUIRED", 0)          \
    X(CLASS_IN_BLOCK,                                                                              \
      "OBJECTS WITH DEFAULT [CON|DE]STRUCTORS OR METHODS ARE ONLY ALLOWED IN THE MODULE LEVEL", 0) \
    X(STATIC_IN_BLOCK, "STATIC MEMBER VARIABLE IN NESTED UDT (ONLY ALLOWED IN TOPLEVEL UDTS)", 0)  \
    X(INCOMPLETE_TYPE, "INCOMPLETE TYPE", 0)                                                       \
    X(NEW_ARRAY_ANY_ONLY, "THE NEW[] OPERATOR ONLY SUPPORTS THE { ANY } INITIALIZATION", 0)        \
    X(NEW_FIXED_STRING, "THE NEW OPERATOR CANNOT BE USED WITH FIXED-LENGTH STRINGS", 0)            \
    X(EXPECTED_INITIALIZER, "EXPECTED INITIALIZER", 0)                                             \
    X(CONST_SELF_NOT_IN_DECLARE, "CONST USED HERE, BUT NOT THE IN THE DECLARE STATEMENT", 0)       \
    X(CONST_NON_MEMBER, "CONST USED ON NON-MEMBER PROCEDURE", 0)                                   \
    X(CONST_CONSTRUCTOR, "CONST USED ON CONSTRUCTOR (NOT NEEDED)", 0)                              \
    X(CONST_DESTRUCTOR, "CONST USED ON DESTRUCTOR (NOT NEEDED)", 0)                                \
    X(NON_CONST_METHOD, "CONST UDT CANNOT INVOKE NON-CONST METHOD", 0)                             \
    X(OVERRIDE_NOT_CONST, "OVERRIDE IS NOT A CONST MEMBER LIKE THE OVERRIDDEN METHOD", 0)          \
    X(OVERRIDE_CONST, "OVERRIDE IS A CONST MEMBER, BUT THE OVERRIDDEN METHOD IS NOT", 0)           \
    X(REFERENCE_NOT_INITIALIZED, "REFERENCE NOT INITIALIZED", 0)                                   \
    X(ARRAY_OF_REFERENCES, "ARRAY OF REFERENCES - NOT SUPPORTED YET", 0)                           \
    X(ILLEGAL_OUTSIDE_COMPOUND, "ILLEGAL OUTSIDE A COMPOUND STATEMENT", 0)                         \
    X(RECURSIVE_DEFINE, "RECURSIVE DEFINE NOT ALLOWED", 0)                                         \
    X(RECURSION_TOO_DEEP, "RECURSION LEVEL TOO DEEP", 0)                                           \
    X(EXPECTED_PP_ENDIF, "EXPECTED '#ENDIF'", 0)                                                   \
    X(EXPECTED_ENDMACRO, "EXPECTED 'ENDMACRO'", 0)                                                 \
    X(ASSERT_FAILED, "#ASSERT CONDITION FAILED", 0)                                                \
    X(USER_ERROR, "", 0)                                                                           \
    X(EXPECTED_END_NAMESPACE, "EXPECTED 'END NAMESPACE'", 0)                                       \
    X(END_NAMESPACE_WITHOUT_NAMESPACE, "END NAMESPACE WITHOUT NAMESPACE", 0)                       \
    X(ILLEGAL_INSIDE_NAMESPACE, "ILLEGAL INSIDE A NAMESPACE BLOCK", 0)                             \
    X(INVALID_PRIORITY, "INVALID PRIORITY ATTRIBUTE", 0)                                           \
    X(EXPECTED_END_EXTERN, "EXPECTED 'END EXTERN'", 0)                                             \
    X(END_EXTERN_WITHOUT_EXTERN, "END EXTERN WITHOUT EXTERN", 0)                                   \
    X(EXPECTED_MINUS, "EXPECTED '-'", 0)

#define BASIC_ERROR_ENUM(name, text, number) BASIC_ERR_##name,

typedef enum {
    BASIC_OK = 0,
    BASIC_ERRORS(BASIC_ERROR_ENUM) BASIC_ERROR_COUNT
} basic_error_code_t;

/* Where basic_raise jumps to, and what it found. */
typedef struct {
    basic_jump_t       jump;
    basic_error_code_t code;
    uint32_t           line; /* 0: no line (an error at the prompt) */

    /* With REPARSE: where the parser is to stop a name's operand, at its
     * "(" (fbc ends the expression there), and the error for the list of
     * arguments it then leaves short (0: EXPECTED ')'). */
    const char        *cut;
    basic_error_code_t cut_short;

    /* A parse error's place in the source: set where the lexer and parser
     * raise one, NULL for any other error. fbc reads a program once, so it
     * reports what is wrong before a parse error first: the checks run
     * again on the source up to there (halt), and the parse error
     * (halt_code, halt_line) stands if they find nothing (semantic_again). */
    const char        *position;
    const char        *preprocessed; /* the position of the preprocessor's error */
    const char        *halt;
    basic_error_code_t halt_code;
    uint32_t           halt_line;

    /* NUMBERED: the number of an error that has no code (ERROR 12345). */
    int32_t number;

    /* USER_ERROR: #ERROR's text, its message. */
    const char *text;
    uint32_t    text_length;

    /* While a program has an error handler (ON ERROR GOTO), basic_raise
     * hands it the error first: it does not come back if it takes it. */
    void  (*trap)(void *owner, basic_error_code_t code, uint32_t line);
    void *trap_owner;
} basic_error_t;

/* A program's line numbers say which of its files they are in: the
 * program's own file is 0, the files it #INCLUDEs 1 and up. */
#define BASIC_FILE_SHIFT     24
#define BASIC_LINE(file, n)  ((uint32_t)(file) << BASIC_FILE_SHIFT | (n))
#define BASIC_LINE_FILE(l)   ((l) >> BASIC_FILE_SHIFT)
#define BASIC_LINE_NUMBER(l) ((l) & ((1u << BASIC_FILE_SHIFT) - 1))

const char                    *basic_error_message(basic_error_code_t code);
uint32_t                       basic_error_number(basic_error_code_t code);
int32_t                        basic_error_value(const basic_error_t *error);
basic_error_code_t             basic_error_code(int32_t number);
basic_error_code_t             basic_kernal_error(int64_t code);
__attribute__((noreturn)) void basic_raise(basic_error_t *error, basic_error_code_t code,
                                           uint32_t line);

#endif

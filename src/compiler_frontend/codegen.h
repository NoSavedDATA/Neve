#pragma once

#include <string>
#include <vector>

#include "llvm/IR/Value.h"



#include "../nsk_cpp.h"
#include "../KaleidoscopeJIT.h"
#include "escape_analysis.h"
#include "include.h"
#include "modules.h"
#include "expressions.h"



using namespace llvm;



extern std::map<std::string,int> fn_stack_offset;
extern std::vector<Value *> thread_pointers;
extern std::map<std::string, std::map<std::string, AllocaInst *>> function_allocas;
extern std::map<std::string,std::map<std::string, Value *>> function_values;
extern std::map<std::string,std::map<Value *, Value *>> function_vecs;
extern std::map<std::string,std::map<std::string, Value *>> function_pointers;
extern std::unordered_map<std::string, llvm::Type*> str_toTy;
extern std::string current_codegen_function;
extern Value *ConditionalTakesV;

extern std::unordered_map<std::string,std::unordered_map<int,Value*>> fn_owned_ret_memory;
extern std::map<std::string, std::map<int, Value *>> fn_memid_to_val;

extern std::map<BasicBlock*, std::map<std::string, Value *>> block_values;
extern std::unordered_map<std::string, std::unordered_map<int,Value*>> ctakens;
extern std::unordered_map<std::string, std::unordered_map<std::string,Value*>> ctakens_var;


extern bool seen_var_attr;




inline void printTy(Value *v) {
    llvm::Type *ty = v->getType();
    ty->print(llvm::errs());
    llvm::errs() << "\n";
}


Value *VoidPtr_toValue(void *vec);
Value *llvm_bf16_to_float(Value *bf16_val);

Function *getFunction(std::string Name);


AllocaInst *CreateEntryBlockAlloca(Function *TheFunction,
                                          StringRef VarName, llvm::Type *);

AllocaInst *CreateEntryBlockAlloca(Function *TheFunction,
                                          llvm::Type *);
AllocaInst *CreateEntryBlockAlloca(llvm::Type *);



std::vector<Value *> GetStrides(Parser_Struct *parser_struct, int, Data_Tree layout, Value *ctx);


void ArrayClearOwned(Value *scope_struct, Data_Tree &dt, Value *ptr,bool);
Value *MapClear(Value *scope_struct, Value *loaded_var,
        Data_Tree inner_dt, bool is_view, bool);

std::string mangle_cargs_proto(std::string fn_name, bool inc=false);

Value *load_alloca(std::string name, std::string type, std::string from_function);

void StoreVal(Function *TheFunction, std::string fn_name, std::string name, Value *val, Data_Tree dt);
Value *LoadVal(std::string fn_name, std::string name, Data_Tree dt);

void FreeOwnedPool(Value *scope_struct, Parser_Struct*);


Type *get_type_from_str(std::string type);
llvm::Type *get_type_from_data(Parser_Struct*,Data_Tree);



bool Check_Is_Compatible_Data_Type(Data_Tree LType, Data_Tree RType, Parser_Struct *parser_struct, int);

bool CheckIsEquivalent(std::string LType, std::string RType);

bool CheckIsSenderChannel(std::string Elements, Parser_Struct *parser_struct, int, std::string LName);


void Allocate_On_Pointer_Stack(Value *, std::string, std::string, Data_Tree, Value *);
void Set_Stack_Top(Value *, std::string);
Value *Load_Pointer_Stack(Value *scope_struct, std::string function_name, std::string var_name);
void Set_Pointer_Stack(Value *scope_struct, std::string function_name, std::string var_name, Value *val);
Value *Load_Stack(Value *scope_struct, const std::string &function_name, const std::string &var_name, const std::string &type);



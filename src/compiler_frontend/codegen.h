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
Value *llvm_float_to_bf16(Value *f32_val);

Function *getFunction(std::string Name);


AllocaInst *CreateEntryBlockAlloca(Function *TheFunction,
                                          StringRef VarName, llvm::Type *);

AllocaInst *CreateEntryBlockAlloca(Function *TheFunction,
                                          llvm::Type *);
AllocaInst *CreateEntryBlockAlloca(llvm::Type *);



std::vector<Value *> GetStrides(Parser_Struct *parser_struct, int,
        std::string, Data_Tree layout, Value *ctx);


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




template <typename BodyFn>
void SkipNullValue(
        Value *scope_struct,
        Value *ptr,
        Function *TheFunction,
        std::string block_name,
        BodyFn &&emit_body) {

    Value *nullPtr = ConstantPointerNull::get(
                cast<PointerType>(int8PtrTy)
            );
    BasicBlock *okBB = BasicBlock::Create(*TheContext, block_name+".cond", TheFunction);
    BasicBlock *AfterBB  = BasicBlock::Create(*TheContext, block_name+".loop", TheFunction);

    Builder->CreateCondBr(
                Builder->CreateICmpEQ(ptr, nullPtr),
                AfterBB, okBB
            );
    
    Builder->SetInsertPoint(okBB);

    emit_body();

    Builder->CreateBr(AfterBB);
    Builder->SetInsertPoint(AfterBB);
}


template <typename SkipPred,
         typename BodyFn,
         typename AfterFn = void(*)(Value*)>
void EmitArrayForEach(
    Value *scope_struct,
    const Data_Tree &dt,
    Value *ptr,
    SkipPred &&should_skip,
    BodyFn &&emit_body,
    AfterFn &&emit_after = [](Value *) {}
) {
    const Data_Tree &inner_dt = dt.Nested_Data[0];
    if (should_skip(inner_dt))
        return;

    Function *TheFunction = Builder->GetInsertBlock()->getParent();
    Value *nullPtr = ConstantPointerNull::get(cast<PointerType>(int8PtrTy));

    Value *array_ptr = Builder->CreateLoad(
        int8PtrTy,
        Builder->CreateStructGEP(struct_types["array"], ptr, 3)
    );
    Value *array_size_gep = Builder->CreateStructGEP(struct_types["array"], ptr, 0);
    Value *array_size = Builder->CreateLoad(intTy, array_size_gep);
    Value *previous_obj = get_scope_obj(scope_struct);

    BasicBlock *CurBB   = Builder->GetInsertBlock();
    BasicBlock *CondBB  = BasicBlock::Create(*TheContext, "foreach.cond", TheFunction);
    BasicBlock *LoopBB  = BasicBlock::Create(*TheContext, "foreach.body", TheFunction);
    BasicBlock *AfterBB = BasicBlock::Create(*TheContext, "foreach.after", TheFunction);

    Builder->CreateCondBr(Builder->CreateICmpEQ(array_ptr, nullPtr), AfterBB, CondBB);

    Builder->SetInsertPoint(CondBB);
    PHINode *loop_var = Builder->CreatePHI(intTy, 2);
    loop_var->addIncoming(const_int(0), CurBB);
    Builder->CreateCondBr(Builder->CreateICmpSLT(loop_var, array_size), LoopBB, AfterBB);

    Builder->SetInsertPoint(LoopBB);
    Value *elem = Builder->CreateLoad(
        int8PtrTy,
        Builder->CreateInBoundsGEP(int8PtrTy, array_ptr, loop_var)
    );

    // p2t("arr");
    // call("print_void_ptr", {ptr});
    // p2t("elem");
    // call("print_void_ptr", {elem});


    emit_body(elem, loop_var, inner_dt);

    Value *next_val = Builder->CreateAdd(loop_var, const_int(1));
    loop_var->addIncoming(next_val, Builder->GetInsertBlock());
    Builder->CreateBr(CondBB);

    Builder->SetInsertPoint(AfterBB);
    set_scope_obj(scope_struct, previous_obj);
    emit_after(array_size_gep);
}

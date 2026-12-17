
#include "llvm/ADT/APFloat.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/IR/BasicBlock.h"
#include "llvm/IR/Constants.h"
#include "llvm/IR/DerivedTypes.h"
#include "llvm/IR/Function.h"
#include "llvm/IR/Instructions.h"
#include "llvm/IR/IRBuilder.h"
#include "llvm/IR/LLVMContext.h"
#include "llvm/IR/Module.h"
#include "llvm/IR/Type.h"
#include "llvm/IR/Verifier.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/Transforms/Utils/Cloning.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm-c/TargetMachine.h"

#include "llvm/MC/TargetRegistry.h"
#include "llvm/Target/TargetMachine.h"
#include "llvm/Target/TargetOptions.h"
#include "llvm/Support/TargetSelect.h"
#include "llvm/IR/LegacyPassManager.h"
#include "llvm/Support/FileSystem.h"
#include "llvm/Support/raw_ostream.h"
#include <cstdint>
#include <execution>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// #include "../../lsp/json.hpp"
#include "../include.h"
#include "codegen.h"
#include "escape_analysis.h"
#include "expressions.h"
#include "include.h"
#include "logging.h"
#include "modules.h"
#include "ownership/include.h"
#include "parser.h"
#include "scope.h"



ExitOnError ExitOnErr;
std::unordered_map<std::string, std::unique_ptr<PrototypeAST>> FunctionProtos;
std::unordered_map<std::string, PrototypeAST*> PriorityProtos;
std::unordered_map<std::string, std::function<llvm::Type*(std::unique_ptr<LLVMContext>&)>> data_register_fn;
std::unordered_map<std::string, std::function<llvm::PointerType*(std::unique_ptr<LLVMContext>&)>> data_ptr_register_fn;



inline void RegisterData() {
    for (auto data_info : data_register_fn) {
        std::string name = data_info.first;
        llvm::Type *ty = data_info.second(TheContext);
        str_toTy[name] = ty;
    }
}

bool need_re_emit_ptx=false;
std::string EmitPtx(bool re_emit) {
    static std::string ptx;
    // std::cout << "Emit ptx " << (ptx.empty()) << "||" << re_emit << "||" << need_re_emit_ptx << "\n";

    if (ptx.empty() || re_emit || need_re_emit_ptx) {
        need_re_emit_ptx = false;

        llvm::SmallString<0> Buffer;
        llvm::raw_svector_ostream OS(Buffer);

        llvm::legacy::PassManager PM;
        if (PtxTM->addPassesToEmitFile(
                PM,
                OS,
                nullptr,
                llvm::CodeGenFileType::AssemblyFile)) {
            std::cerr << "CANNOT EMIT PTX\n";
            std::exit(1);
        }

        auto ClonedModule = llvm::CloneModule(*PtxModule);
        PM.run(*ClonedModule);

        ptx.assign(Buffer.data(), Buffer.size());
    }
    // std::cout << "FULL ptx: " << ptx << "\n";

    return ptx;
}
void InitializeModule() {
  // Open a new context and module.
  TheContext = std::make_unique<LLVMContext>();
  TheModule = std::make_unique<Module>("my cool jit", *TheContext);
  CurModule = TheModule.get();
  PtxModule = std::make_unique<Module>("neve_gpu", *TheContext);
  if (IsJIT) { // As jit
      TheModule->setDataLayout(TheJIT->getDataLayout());
  }
  else { // As compiler
      char *triple_c = LLVMGetDefaultTargetTriple();
      std::string TargetTriple(triple_c);
      LLVMDisposeErrorMessage(triple_c);

      std::string Error;
      auto Target = TargetRegistry::lookupTarget(TargetTriple, Error);

      TargetOptions opt;
      auto RM = std::optional<Reloc::Model>();

      CTM = std::unique_ptr<TargetMachine>(
        Target->createTargetMachine(TargetTriple, "x86-64-v3", "+sse2", opt, RM)
    );
  }

  {
    std::string Error;
    auto Target = llvm::TargetRegistry::lookupTarget("nvptx64", Error);

    llvm::TargetOptions Opt;
    auto RM = std::optional<llvm::Reloc::Model>();

    PtxTM = std::unique_ptr<llvm::TargetMachine>(
        Target->createTargetMachine(
            "nvptx64-nvidia-cuda",
            "sm_89",          // or sm_70, sm_86, etc
            "",
            Opt,
            RM
        )
    );
    PtxModule->setDataLayout(PtxTM->createDataLayout());
    PtxModule->setTargetTriple(llvm::Triple("nvptx64-nvidia-cuda"));
  }
  llvm::PointerType *PtrTy = llvm::PointerType::getUnqual(*TheContext);

  llvm::GlobalVariable *PtxGlobal = TheModule->getNamedGlobal("global_ptx_str");
  if (!PtxGlobal) {
        PtxGlobal = new llvm::GlobalVariable(
            *TheModule,
            PtrTy,
            false,
            llvm::GlobalValue::InternalLinkage,
            llvm::ConstantPointerNull::get(PtrTy),
            "global_ptx_str"
        );
  }


  // Create a new builder for the module.
  Builder = std::make_unique<IRBuilder<>>(*TheContext);

  floatPtrTy = Type::getFloatTy(*TheContext)->getPointerTo();
  int8PtrTy = Type::getInt8Ty(*TheContext)->getPointerTo();
  int8Ty = Type::getInt8Ty(*TheContext);
  intTy = Type::getInt32Ty(*TheContext);
  int16Ty = Type::getInt16Ty(*TheContext);
  bf16Ty = Type::getInt16Ty(*TheContext);
  int64Ty = Type::getInt64Ty(*TheContext);
  floatTy = Type::getFloatTy(*TheContext);
  halfTy = Type::getHalfTy(*TheContext);
  boolTy = Type::getInt1Ty(*TheContext);
  voidTy = Type::getVoidTy(*TheContext);
  ShallCodegen = true;
  seen_var_attr = false;
  tuple_cache.clear();

  Generate_Struct_Types();
  str_toTy = {{"char", int8Ty}, {"i8", int8Ty}, {"int", intTy},
              {"i64", int64Ty}, {"i16", int16Ty},
              {"bool", boolTy}, {"float_ptr", floatPtrTy}, {"void", voidTy},
              {"half", halfTy}, {"bf16", int16Ty},
              {"float", floatTy}, {"void", voidTy}, {"str", struct_types["DT_str"]}};

  for (auto &pair : PriorityProtos)
      pair.second->codegen();



  Generate_LLVM_Functions();
  Generate_Lib_Functions();
  RegisterData();
  Generate_Class_Types();

  //===----------------------------------------------------------------------===//
  // Scalar   Operations
  //===----------------------------------------------------------------------===//

  //
  TheModule->getOrInsertFunction("printf", FunctionType::get(
      intTy,
      {int8PtrTy},
      true
  ));
  PtxModule->getOrInsertFunction("printf", FunctionType::get(
      intTy,
      {int8PtrTy},
      true
  ));
  PtxModule->getOrInsertFunction("vprintf", FunctionType::get(
      intTy,
      {int8PtrTy, int8PtrTy},
      false
  ));

  // 
  FunctionType *fmaxTy = FunctionType::get( //TODO: automatic type detection for max and min
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext), Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("max", fmaxTy);


  FunctionType *mallocType = FunctionType::get(
        int8PtrTy, 
        {int64Ty}, 
        false
  );
  TheModule->getOrInsertFunction("malloc", mallocType);

  // 
  FunctionType *fminTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext), Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("min", fminTy);


  // 
  FunctionType *flog2Ty = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("logE2f", flog2Ty);


  // 
  FunctionType *roundTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("roundE", roundTy);


  // 
  FunctionType *logical_notTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("logical_not", logical_notTy);


  // 
  FunctionType *dir_existsTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("dir_exists", dir_existsTy);


  // 
  FunctionType *path_existsTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("path_exists", path_existsTy);


  // 
  FunctionType *floorTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("floorE", floorTy);

  //
  FunctionType *str_DeleteTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("str_Delete", str_DeleteTy);


  //  
  FunctionType *sleepTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy, Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("__slee_p_", sleepTy);

  
  FunctionType *silent_sleepTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy, Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("silent_sleep", silent_sleepTy);



	FunctionType *pthread_create_auxTy= FunctionType::get(
		int8PtrTy,
		{int8PtrTy, int8PtrTy, int8PtrTy, int8PtrTy},
		false
	);
	TheModule->getOrInsertFunction("pthread_create_aux", pthread_create_auxTy);

	FunctionType *pthread_join_auxTy= FunctionType::get(
		int8PtrTy,
		{int64Ty},
		false
	);
	TheModule->getOrInsertFunction("pthread_join_aux", pthread_join_auxTy);









  

  FunctionType *LockTy = FunctionType::get(
    Type::getVoidTy(*TheContext),
    {int8PtrTy},
    false);
  TheModule->getOrInsertFunction("LockMutex", LockTy);

  FunctionType *UnlockMutexTy = FunctionType::get(
    Type::getVoidTy(*TheContext),
    {int8PtrTy},
    false);
  TheModule->getOrInsertFunction("UnlockMutex", UnlockMutexTy);


  //===----------------------------------------------------------------------===//
  // Str Ops
  //===----------------------------------------------------------------------===//






  //
  FunctionType *to_stringTy = FunctionType::get(
      int8PtrTy,
      {Type::getFloatTy(*TheContext)},
      false
  );
  TheModule->getOrInsertFunction("to_string", to_stringTy);


  //
  FunctionType *cat_str_floatTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("cat_str_float", cat_str_floatTy);


  

  FunctionType *PrintFloatTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false 
  );
  TheModule->getOrInsertFunction("PrintFloat", PrintFloatTy);

  FunctionType *UnbugFloatTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {Type::getFloatTy(*TheContext)},
      false 
  );
  TheModule->getOrInsertFunction("UnbugFloat", UnbugFloatTy);

 
  
  FunctionType *SplitStringTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("SplitString", SplitStringTy);


  //
  FunctionType *SplitStringIndexateTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy, int8PtrTy, Type::getFloatTy(*TheContext)},
      false 
  );
  TheModule->getOrInsertFunction("str_split_idx", SplitStringIndexateTy);

  
  //
  FunctionType *str_to_floatTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("str_to_float", str_to_floatTy);


  //
  FunctionType *CopyStringTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("CopyString", CopyStringTy);


  //
  FunctionType *appendTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("append", appendTy);


  //
  FunctionType *objAttr_var_from_varTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("objAttr_var_from_var", objAttr_var_from_varTy);


  //
  FunctionType *objAttr_var_from_vecTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("objAttr_var_from_vec", objAttr_var_from_vecTy);


  //
  FunctionType *objAttr_vec_from_varTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("objAttr_vec_from_var", objAttr_vec_from_varTy);


  //
  FunctionType *objAttr_vec_from_vecTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("objAttr_vec_from_vec", objAttr_vec_from_vecTy);





  //
  FunctionType *PrintStrTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy}, 
      false 
  );
  TheModule->getOrInsertFunction("PrintStr", PrintStrTy);


  //
  FunctionType *PrintStrVecTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy}, 
      false 
  );
  TheModule->getOrInsertFunction("PrintStrVec", PrintStrVecTy);


  //
  FunctionType *PrintFloatVecTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy}, 
      false 
  );
  TheModule->getOrInsertFunction("PrintFloatVec", PrintFloatVecTy);



  FunctionType *str_vec_printTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy, int8PtrTy}, 
      false 
  );
  TheModule->getOrInsertFunction("str_vec_print", str_vec_printTy);


  //
  FunctionType *LoadStrVecOnDemandTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("LoadStrVecOnDemand", LoadStrVecOnDemandTy);


  
  


  //
  FunctionType *LenStrVecTy = FunctionType::get(
      Type::getFloatTy(*TheContext),
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("LenStrVec", LenStrVecTy);


  //
  FunctionType *ShuffleStrVecTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ShuffleStrVec", ShuffleStrVecTy);


  //
  FunctionType *IndexStrVecTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, Type::getFloatTy(*TheContext)}, 
      false 
  );
  TheModule->getOrInsertFunction("IndexStrVec", IndexStrVecTy);


  //
  FunctionType *IndexClassStrVecTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy, Type::getFloatTy(*TheContext)}, 
      false 
  );
  TheModule->getOrInsertFunction("str_vec_Idx", IndexClassStrVecTy);

  


  FunctionType *nullptr_getTy = FunctionType::get(
      int8PtrTy,
      {}, 
      false 
  );
  TheModule->getOrInsertFunction("nullptr_get", nullptr_getTy);


  // char *
  FunctionType *shuffle_strTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("shuffle_str", shuffle_strTy);


  //===----------------------------------------------------------------------===//
  // DT_file
  //===----------------------------------------------------------------------===//

  //
  FunctionType *openTy = FunctionType::get(
      intTy,
      {int8PtrTy, intTy},
      false 
  );
  TheModule->getOrInsertFunction("open", openTy);

  //
  FunctionType *readTy = FunctionType::get(
      int64Ty,
      {intTy, int8PtrTy, intTy},
      false 
  );
  TheModule->getOrInsertFunction("read", readTy);

  //
  FunctionType *closeTy = FunctionType::get(
      voidTy,
      {intTy},
      false 
  );
  TheModule->getOrInsertFunction("close", closeTy);

  //
  FunctionType *fexistsTy = FunctionType::get(
      boolTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("fexists", fexistsTy);


  

  //===----------------------------------------------------------------------===//
  // Other Ops
  //===----------------------------------------------------------------------===//
 

  //
  FunctionType *GetEmptyCharTy = FunctionType::get(
      int8PtrTy,
      {},
      false 
  );
  TheModule->getOrInsertFunction("GetEmptyChar", GetEmptyCharTy);
  

  //
  FunctionType *FreeCharTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("FreeChar", FreeCharTy);
  

  //
  FunctionType *FreeCharFromFuncTy = FunctionType::get(
      Type::getVoidTy(*TheContext),
      {int8PtrTy},
      false
  );
  TheModule->getOrInsertFunction("FreeCharFromFunc", FreeCharFromFuncTy);
  

  //
  FunctionType * ConcatStrTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ConcatStr", ConcatStrTy);
  

  //
  FunctionType * ConcatStrFreeLeftTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ConcatStrFreeLeft", ConcatStrFreeLeftTy);
  

  //
  FunctionType * ConcatStrFreeRightTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ConcatStrFreeRight", ConcatStrFreeRightTy);
  

  //
  FunctionType * ConcatStrFreeTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ConcatStrFree", ConcatStrFreeTy);

  
  //
  FunctionType * ConcatNumToStrTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, Type::getInt32Ty(*TheContext)},
      false 
  );
  TheModule->getOrInsertFunction("ConcatNumToStr", ConcatNumToStrTy);

  
  //
  FunctionType * ConcatNumToStrFreeTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, Type::getInt32Ty(*TheContext)},
      false 
  );
  TheModule->getOrInsertFunction("ConcatNumToStrFree", ConcatNumToStrFreeTy);
  



  //
  FunctionType * ConcatScopeStrTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy, int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("ConcatScopeStr", ConcatScopeStrTy);
    
  
  FunctionType *print_codegenTy = FunctionType::get(
      int8PtrTy,
      {int8PtrTy},
      false 
  );
  TheModule->getOrInsertFunction("print_codegen", print_codegenTy);

  // FunctionType *GC_write_barrier_objTy= FunctionType::get(
		// Type::getVoidTy(*TheContext),
		// {int8PtrTy, int8PtrTy, int8PtrTy->getPointerTo(), int8PtrTy, Type::getInt16Ty(*TheContext)},
		// false
  // );
  // TheModule->getOrInsertFunction("GC_write_barrier_obj", GC_write_barrier_objTy);

  TheModule->getOrInsertFunction(
    "posix_memalign",
    FunctionType::get(Type::getInt32Ty(*TheContext),
                      {int8PtrTy->getPointerTo(), // void**
                       Type::getInt64Ty(*TheContext),                   // alignment
                       Type::getInt64Ty(*TheContext)},                  // size
                      false));

  //
  FunctionType *printTy = FunctionType::get(
      voidTy,
      {int8PtrTy, int8PtrTy, int8PtrTy, int8PtrTy, int8PtrTy, int8PtrTy}, 
      true 
  );
  TheModule->getOrInsertFunction("print", printTy);

  

}


void print_allBB() {
    for (Function &F : *TheModule) {
        for (BasicBlock &BB : F) {
            for (Instruction &I : BB) {
                if (auto *BI = dyn_cast<BranchInst>(&I)) {
                    errs() << "Branch @" << BI
                           << " in function " << &F << "\n";

                    for (unsigned i = 0; i < BI->getNumSuccessors(); ++i) {
                        BasicBlock *Succ = BI->getSuccessor(i);
                        errs()
                            << "  succ " << i
                            << " BB=" << Succ
                            << " parent=" << Succ->getParent()
                            << "\n";
                    }
                }
            }
        }
    }
}






// nlohmann::json FunctionAST::toJSON() {
//     std::cout << "FUNCTION AST JSON" << ".\n";
    
//     nlohmann::json j;
//     j["type"] = "function";
//     j["name"] = Proto->getName();
//     j["return"] = Proto->ReturnType.Type;

//     j["args"] = nlohmann::json::array();
//     int len = Proto->Args.size();
//     for (int i=1; i<len; ++i) {
//         nlohmann::json arg_j;
//         arg_j["name"] = Proto->Args[i];
//         arg_j["type"] = Proto->Types[i-1].toString();
//         j["args"].push_back(arg_j);
//     }
//     return j;
// }


const PrototypeAST& FunctionAST::getProto() const {
  return *Proto;
}

const std::string& FunctionAST::getName() const {
  return Proto->getName();
}


void SetKernelVars(std::string function_name) {
    FunctionCallee tid_x = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.tid.x", Builder->getInt32Ty());
    FunctionCallee tid_y = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.tid.y", Builder->getInt32Ty());
    FunctionCallee tid_z = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.tid.z", Builder->getInt32Ty());

    FunctionCallee ctaid_x = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ctaid.x", Builder->getInt32Ty());
    FunctionCallee ctaid_y = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ctaid.y", Builder->getInt32Ty());
    FunctionCallee ctaid_z = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ctaid.z", Builder->getInt32Ty());

    FunctionCallee ntid_x = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ntid.x", Builder->getInt32Ty());
    FunctionCallee ntid_y = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ntid.y", Builder->getInt32Ty());
    FunctionCallee ntid_z = PtxModule->getOrInsertFunction(
        "llvm.nvvm.read.ptx.sreg.ntid.z", Builder->getInt32Ty());

    Value *bdim_x = Builder->CreateCall(ntid_x);
    Value *bdim_y = Builder->CreateCall(ntid_y);
    Value *bdim_z = Builder->CreateCall(ntid_z);

    Value *total_threads = Builder->CreateMul(Builder->CreateMul(bdim_x, bdim_y), bdim_z);
    Value *num_warps     = Builder->CreateUDiv(Builder->CreateAdd(total_threads, const_int(31)), const_int(32));

    Value *tid   = Builder->CreateCall(tid_x);
    Value *tid_y_val = Builder->CreateCall(tid_y);
    Value *tid_z_val = Builder->CreateCall(tid_z);

    Value *bid   = Builder->CreateCall(ctaid_x);
    Value *bid_y = Builder->CreateCall(ctaid_y);
    Value *bid_z = Builder->CreateCall(ctaid_z);

    Value *warp  = Builder->CreateUDiv(tid, const_int(32));
    Value *lane  = Builder->CreateURem(tid, const_int(32));

    function_values[function_name]["tN"]    = total_threads;
    function_values[function_name]["tx"]    = tid;
    function_values[function_name]["ty"]    = tid_y_val;
    function_values[function_name]["tz"]    = tid_z_val;
    function_values[function_name]["bx"]    = bid;
    function_values[function_name]["by"]    = bid_y;
    function_values[function_name]["bz"]    = bid_z;
    function_values[function_name]["warp"]  = warp;
    function_values[function_name]["warps"] = num_warps;
    function_values[function_name]["lane"]  = lane;
}


Function *FunctionAST::codegen_gpu(int idx, std::vector<std::unique_ptr<Arg_Pair>> *dynamic_args) {

  auto &P = *Proto;

  // FunctionProtos[Proto->getName()] = std::move(Proto);
  std::string function_name = P.getName();
  std::string base_name = P.BaseName;


  std::string fn_name = function_name;
  if (idx>=0)
      fn_name += "_" + std::to_string(idx);
  

  // Function *TheFunction = PtxModule->getFunction(fn_name); 
  Function *TheFunction = getGpuFn(fn_name); 
  if(!TheFunction) {
    LogError(-1, "PTX function " + fn_name + " not found.\n");
    std::exit(0);
  }




  auto prev_module = CurModule;
  CurModule = PtxModule.get();
  auto oldBuilder = std::move(Builder);

  Builder = std::make_unique<llvm::IRBuilder<>>(*TheContext);

  BasicBlock *BB = BasicBlock::Create(*TheContext, "entry", TheFunction);
  Builder->SetInsertPoint(BB);


  Value *scope_struct = ConstantPointerNull::get(
            cast<PointerType>(int8PtrTy)
        );


  int smem_arg_offset = (P.got_smem) ? 1 : 0;

  int args_count = P.Args.size()+smem_arg_offset; // +1 for smem
  auto it = TheFunction->arg_begin();
    if (begins_with(function_name, "layout_set"))
        LogBlue("fn: " + function_name);
  for (int i=0; i<args_count; ++i, ++it) {
        llvm::Argument &Arg = *it;
        

        std::string arg_name = Arg.getName().str();
        // if (arg_name=="smem_offset") {
        //     LogBlue("GOT SMEM: " + fn_name);
        // } else 
        //     std::cout << "arg " << fn_name << " : " << arg_name << "\n";
        function_values[fn_name][arg_name] = &Arg;

        if (Fn_Compiled_Values[fn_name].layouts.count(arg_name))
            data_typeVars[fn_name][arg_name] = Fn_Compiled_Values[fn_name].layouts[arg_name]; 
        if (begins_with(function_name, "layout_set"))
            LogBlue("    Arg: " + arg_name);
  }

  if (idx>=0)
      parser_struct->cvalues = Fn_Compiled_Values[fn_name];



  for (auto &[name, value] : function_values[fn_name]) {
        Data_Tree dt = data_typeVars[fn_name][name];
        // std::cout << "SET " << name << " TO " << "\n";
        // dt.Print();
        if (dt.Type=="layout")
            layout_strides[fn_name][name] = GetStrides(parser_struct, P.Line, dt, scope_struct);
  }

  
  SetKernelVars(function_name);

  Body[0]->sfn(fn_name);

  for (auto &body : Body) {
      body->Traverse([](ExprAST *node) {
          node->Checks();
      });
  }


  for (auto &body : Body) {
    // if (idx>=0) // is comp specialization
    body->SetCValues(parser_struct);
    // }
    // std::cout << "(gpu)" << typeid(*body).name() << "\n";
    // std::cout << "idx: " << idx << "\n";
    // std::cout << "codegen " << parser_struct->fn() << "\n";
    body->codegen(scope_struct);
  }

  if(!Builder->GetInsertBlock()->getTerminator())
      Builder->CreateRetVoid(); 


  Builder = std::move(oldBuilder);
  CurModule = prev_module;

  // if (begins_with(function_name, "layout"))
    // PtxModule->print(llvm::errs(), nullptr);

  // if (verifyFunction(*TheFunction, &errs()))
  //   errs() << "Invalid function!\n";


  return TheFunction;
}








void EvaluateBorrow(Function *TheFunction, Parser_Struct *parser_struct,
        int line,
        std::string base_name, std::string fn, int memid) {
    if (!fn_borrows[base_name].count(memid))
        return;


    std::vector<ExprBranch> branch = fn_borrows[base_name][memid];
    int cap = branch[0].cap;
    int branch_id = branch[0].cstmt;
    int size = fn_borrows_c[base_name][memid];

    // std::cout << "<>"<< base_name << " -- " << memid << " | size: " << size << " | cap: " << cap << "\n";


    bool is_partial_take = in_vec(memid, fn_borrows_incomplete[base_name]);
    bool has_alias = in_composite(memid, fn_memid_alias[base_name]);


    if (ctakens[fn].count(memid)==0&&
            (has_alias||is_partial_take)) { // ignore args ctakens
        // p2t("fn ctaken " + fn + ": " + std::to_string(memid) + ", is partial: "\
        //         + std::to_string(is_partial_take) + " is alias: " \
        //         + std::to_string(has_alias));
        AllocaInst *alloca = CreateEntryBlockAlloca(TheFunction, "ctaken_"+std::to_string(memid), boolTy);
        ctakens[fn][memid] = alloca;
        Builder->CreateStore(const_bool(false), alloca);
    }


    return;

    if (size>cap&&cap!=0 || (cap==0&&size>1)) {
        std::cout << "size " << size << "\n";
        std::cout << "cap " << cap << "\n";
        LogErrorS(line, base_name + ". The code may try to borrow " +std::to_string(memid)+ " in non mutually exclusive branches.");
    }


    if(!fn_bad_borrows.count(base_name))
        return;

    if (in_vec(memid, fn_bad_borrows[base_name])) {
        int error = std::get<1>(fn_bad_borrows[base_name][0]);
        int line = std::get<2>(fn_bad_borrows[base_name][0]);

        switch (error) {
            case 0:
                LogErrorS(line, "Tried to use borrowed variable after its owner has been deleted.");
                break;
            case 1:
                LogErrorS(line, "The code may try to borrow a value in non mutually exclusive branches.");
                break;
            case 2:
                LogErrorS(line, "Can only take ownership inside a loop when the variable is defined in the loop itself.");
                break;
            case 3:
                LogErrorS(line, "Cannot assign a GC allocated object to an owned.");
                break;
            default:
                break;
        }
    }
}






Function *FunctionAST::codegen() {
  if (not ShallCodegen)
    return nullptr;


  if (parser_struct->gpu>0) {
      return codegen_gpu();
  }
  
  // Transfer ownership of the prototype to the FunctionProtos map, but keep a
  // reference to it for use below.

  PrototypeAST *P;
  if (!Proto) {
    P = FunctionProtos[parser_struct->fn()].get();
  }
  else {
    P = Proto.get();
    FunctionProtos[Proto->getName()] = std::move(Proto);
  }
  parser_struct->self_obj_owned = P->CArgs.self_obj_owned;


  int idx = P->CArgs.version;

  if (function_name == "")
      function_name = P->getName();
  std::string base_name = P->BaseName;
  parser_struct->sfn(function_name);
  check_branch = ExprBranch();
  // std::cout << "Codegen fn: " << function_name << "\n";




  Function *TheFunction = getFunction(function_name);
  if (!TheFunction)
    return nullptr;

  // If this is an operator, install it.

  // Create a new basic block to start insertion into.
  BasicBlock *BB = BasicBlock::Create(*TheContext, "entry", TheFunction);
  Builder->SetInsertPoint(BB);



  Value *scope_struct;
  if(function_name=="__anon_expr") {
    scope_struct = callret("scope_struct_CreateFirst", {}); 
    call("scope_struct_Alloc_GC", {scope_struct});
    function_values[function_name]["QQ_stack_top"] = const_int(0);
    fn_stack_offset[function_name] = 0;
  }
  
  

  // if (begins_with(function_name, "Res"))
  //     std::cout << "\n\t\033[32mcall: " << function_name << "\033[0m\n\n";


  float val;
  int i = 0;
  int args_count = P->Args.size();
  auto it = TheFunction->arg_begin();


  for (int i=0; i<args_count; ++i, ++it) {
    llvm::Argument &Arg = *it;

    std::string arg_name = Arg.getName().str();

    if (arg_name == "scope_struct") {
        StructType *st = struct_types["scope_struct"];
        scope_struct = &Arg;
        Value *stack_top_value_gep = Builder->CreateStructGEP(st, scope_struct, 3); 
        function_values[function_name]["QQ_stack_top"] = Builder->CreateLoad(intTy, stack_top_value_gep);
        fn_stack_offset[function_name] = 0;
    } else if (begins_with(arg_name, "__ctaken_")) {
        int arg_memid = std::stoi(remove_substring(arg_name, "__ctaken_"));
        if (map_has_val(fn_arg_memid[base_name], arg_memid)) {
            auto result = get_key_for_val(fn_arg_memid[base_name], arg_memid);
            ctakens_var[function_name][arg_name] = &Arg;
            // p2t("param ctaken: " + arg_name);
            // call("print_void_ptr", {&Arg});
            // std::cout << "\n\t\033[33mGOTCHA " << result.value() << "\033[0m\n\n";
        }
        // p2t("Param ctaken " + function_name + ": " + std::to_string(arg_memid));
        ctakens[function_name][arg_memid] = &Arg;
    } else {
        function_values[function_name][arg_name] = &Arg;
        StoreVal(TheFunction, function_name, arg_name, &Arg,
                    data_typeVars[function_name][arg_name]);

        if (!fn_arg_memid[base_name].count(arg_name))
            continue;
        int memid = fn_arg_memid[base_name][arg_name];
        Data_Tree dt = data_typeVars[function_name][arg_name];
        if (memid!=OM_non_obj&&fn_borrows[base_name].count(memid)>0)
            OwnedValues[function_name].push_back({memid, dt, &Arg, 3});
        // if(begins_with(function_name, "ResidualModul"))
        //     std::cout << "\n\t\033[32marg to val " << function_name << ": " << arg_name << " -- " << memid <<  "\033[0m\n\n";
        if (memid!=OM_non_obj) {
            fn_memid_to_val[function_name][memid] = &Arg;
        }
    }
  }



  
  Value *RetVal;

  if(function_name=="main") {
    scope_struct = callret("scope_struct_CreateFirst", {}); 
    call("prebuild", {});
    call("scope_struct_Alloc_GC", {scope_struct});
    function_values[function_name]["QQ_stack_top"] = const_int(0);
    fn_stack_offset[function_name] = 0;
  }

  Body[0]->sfn(parser_struct->fn());

  // Solve templates
  std::unordered_map<int, int> ownid_to_memid;


  for (auto &body : Body) {

    body->SetCValues(parser_struct);

    body->Traverse([&ownid_to_memid, &idx, this](ExprAST *node) {
        if (idx>=0&&node->parser_struct!=nullptr&&parser_struct!=nullptr) {
            node->parser_struct->cvalues = parser_struct->cvalues;
        }
        if (auto *stmt = dynamic_cast<Nameable*>(node)) {
            if (stmt->IsOwnedUnique)
                ownid_to_memid[stmt->Ownedids[0]] = stmt->Memids[0];
        }
        if (auto *stmt = dynamic_cast<DataExprAST*>(node)) {
            int i=0;
            for(auto &[name, expr] : stmt->VarNames) {
                if (stmt->Ownedids[i]!=OM_non_obj) {
                    ownid_to_memid[stmt->Ownedids[i]] = stmt->Memids[i];
                }
                i++;
            }
        }
        if (auto *stmt = dynamic_cast<NewExprAST*>(node)) {
            if (stmt->OwnedId!=OM_non_obj)
                ownid_to_memid[stmt->OwnedId] = stmt->MemId;
        }
        if (auto *stmt = dynamic_cast<NameableCall*>(node)) {
            if (stmt->OwnedId!=OM_non_obj)
                ownid_to_memid[stmt->OwnedId] = stmt->MemId;
        }
        if (auto *stmt = dynamic_cast<BinaryExprAST*>(node)) {
            if (stmt->OwnedId!=OM_non_obj&&stmt->Op!='=')
                ownid_to_memid[stmt->OwnedId] = stmt->Memids[0];
        }
    });
  }


  // if (begins_with(function_name, "ResidualModule_f")) {
  //     std::cout << "------------------------ " << "\n";
  //     std::cout << "------------------------ " << "\n";
  //     std::cout << "------------------------ " << "\n";

  //   for(auto &[ownid, memid] : ownid_to_memid)
// std::cout << function_name <<  " MAP  " << ownid << " TO " << memid << "\n";

  //     std::cout << "------------------------ " << "\n";
  //     std::cout << "------------------------ " << "\n";
  //     std::cout << "------------------------ " << "\n";
  // }





  for (auto &[owned, memid] : ownid_to_memid) {
      // std::cout << "\n\t\033[32mtie " << function_name << " memid " << memid << " to ownedid " << owned << "\033[0m\n\n";
      memid_to_ownedid[function_name][memid] = owned;
      EvaluateBorrow(TheFunction, parser_struct, P->Line, P->BaseName, function_name, memid);
  }
  
  for (auto &[dt, _, name, _, memid] : P->CArgs.borrows) {
    // std::cout << "handle borrow " << function_name << " | " << name << " | " << memid << "\n";
    EvaluateBorrow(TheFunction, parser_struct, P->Line, P->BaseName, function_name, memid);
  }


  SetFnOwn(parser_struct, scope_struct, base_name, function_name, Body);


  // Codegen
  for (auto &body : Body) {
    // std::cout << "(fn_ast codegen)" << typeid(*body).name() << "\n";
    // if (auto *stmt = dynamic_cast<NameableCall*>(body.get()))
    //     std::cout << "(fn_ast codegen of) " << stmt->Callee << "\n";
    RetVal = body->codegen(scope_struct);
  }


  if (RetVal) {
    if(!Builder->GetInsertBlock()->getTerminator()) {
        Clear_Fn_Owned_Values(scope_struct, parser_struct);
        FreeOwnedPool(scope_struct, parser_struct);
        
        Data_Tree ret_dt = fn_ret_dt[function_name];
        if (ret_dt.Type=="void")
            Builder->CreateRetVoid();
        else {
            llvm::Type *retTy = get_type_from_data(parser_struct,
                                    ret_dt);
            llvm::Constant *nullValue = llvm::Constant::getNullValue(retTy);
            Builder->CreateRet(nullValue);
        }
    }
    // if (TheFunction->getName()=="foo")
    // if (TheFunction->getName().starts_with("Transformer_forw"))
    //     TheFunction->print(llvm::errs());


    // print_allBB();
    // Validate the generated code, checking for consistency.
    // verifyFunction(*TheFunction);
    //
    // TheModule->print(llvm::errs(), nullptr);
    //
    // verifyFunction(*TheFunction, &errs());
    return TheFunction;
  } 

  // Error reading body, remove function.
  TheFunction->eraseFromParent();


  return nullptr;
}


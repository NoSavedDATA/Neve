#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "llvm/IR/Value.h"
#include "llvm/IR/Instructions.h"

#include "../runtime/data_types/data_tree.h"
#include "../runtime/compiler_frontend/parser_struct.h"

using namespace llvm;

struct CompiledArgs;
struct Arg_Pair;
class TemplateAST;
//===----------------------------------------------------------------------===//
// Abstract Syntax Tree (aka Parse Tree)
//===----------------------------------------------------------------------===//

enum MemTy {
    newTy = 0,
    ownTy = 1,
    borrowTy = 2,
    unkmemTy = 3,
};

class ExprBranch {
    public:
        uint16_t depth=0, cstmt=0, cap=0, memid=0;
        ExprBranch();
        ExprBranch(uint16_t);
        ExprBranch(int);
        ExprBranch(uint16_t,uint16_t,uint16_t,uint16_t);

        // ExprBranch(uint64_t packed) {
        //     depth = (packed >> 48) & 0xFFFF;
        //     cstmt = (packed >> 32) & 0xFFFF;
        //     cap   = (packed >> 16) & 0xFFFF;
        //     memid = packed & 0xFFFF;
        // }

        // operator uint64_t() const {
        //     return ((uint64_t)depth << 48) | 
        //            ((uint64_t)cstmt << 32) | 
        //            ((uint64_t)cap << 16) | 
        //            ((uint64_t)memid);
        // }

        bool IsNull();
        bool IsCstmtSkip();
        uint64_t pack64();
};

/// ExprAST - Base class for all expression nodes.
class ExprAST {
  public:
    virtual ~ExprAST() = default;
    std::string Type = "None";
    std::string ReturnType = "None";
    std::string Name = "Unnamed";
    bool isSelf = false;
    bool isAttribute = false;
    std::string _pre_dot = "";
    bool isVec = false;
    bool isList = false;
    bool has_memid = false;
    bool isVarLoad = false;
    bool SolverIncludeScope = true;
    bool NameSolveToLast = true;
    bool isMessage = false;
    int Line=-1;
    ExprBranch BranchId=ExprBranch(2);
    Parser_Struct *parser_struct=nullptr;
    ExprAST *Parent=nullptr;
  
    Data_Tree data_type = Data_Tree("");

  
  

    virtual inline void sfn(std::string fn) {
        if (!parser_struct)
            return;
        parser_struct->sfn(fn);
    }

    virtual Value *codegen(Value *scope_struct) = 0;
    virtual Data_Tree GetDataTree(bool from_assignment=false);

    virtual void SetType(std::string Type);
    virtual void SetReturnType(std::string ReturnType);
  
    virtual void SetIsVarLoad(bool isVarLoad);
    virtual bool GetIsVarLoad();
  
    virtual bool GetNameSolveToLast(); 
    virtual void SetNameSolveToLast(bool NameSolveToLast); 
    virtual bool GetIsView();
  
    virtual void SetSelf(bool Self); 
    virtual bool GetSelf(); 
  
    virtual void SetSolverIncludeScope(bool SolverIncludeScope); 
    virtual bool GetSolverIncludeScope(); 
  
    virtual void SetIsAttribute(bool Attribute); 
    virtual bool GetIsAttribute(); 
    

    virtual void SetMemId(); 
    virtual void SetMemId(std::unordered_map<int, uint64_t>&); 

  
    virtual void SetPreDot(std::string pre_dot); 
    virtual std::string GetPreDot(); 
  
    virtual std::string GetName(); 
    virtual void SetName(std::string Name); 


    virtual void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false);
    virtual void TraversePost(const std::function<void(ExprAST*)>& fn);


    virtual int GetIsOwned(); 

    virtual void Checks(); 


    virtual bool IsSimpleVar(); 

    virtual bool IsOwnableExpr(); 
    
    virtual void SetIsVec(bool); 
    virtual bool GetIsVec(); 
  
    virtual void SetIsList(bool); 
    virtual bool GetIsList(); 

    virtual void SetIsMsg(bool); 
    virtual bool GetIsMsg(); 
    virtual void SetCValues(Parser_Struct *);

    virtual std::vector<int> GetMemId(); 
    virtual std::optional<Value*> GetCtaken(); 

    virtual int GetBranchId();


    virtual bool GetNeedGCSafePoint();
    // virtual nlohmann::json toJSON();
};


void GetOutermostConditionalExpr(int cstmt, std::string fn_name, ExprAST *&expr,
                                 int tgt_branch=0);


struct CallArgsTy {
    std::vector<Data_Tree> dts;
    bool has=false, is_op=false, self_obj_owned=false;
    std::vector<int8_t> i8s;
    std::vector<int16_t> i16s;
    std::vector<int> ints;
    std::vector<int64_t> i64s;
    std::vector<float> floats;
    std::vector<std::string> strings;
    std::vector<std::string> args;
    std::string version_str = "";
    std::vector<std::tuple<int,int,std::string>> partialtakes;
    int version = -1;
    TemplateAST *template_ast=nullptr;
    Data_Tree template_ret;
    FnCompiledValues cvalues;
    std::unordered_map<std::string, int> dyn_args_dict;
    std::vector<std::tuple<Data_Tree, std::string, std::string, int, int>> borrows;

    CallArgsTy(std::vector<Data_Tree> dts);
    CallArgsTy(std::vector<std::unique_ptr<ExprAST>> *stmt=nullptr);
};

struct ArgsHasher {
    std::size_t operator()(const CallArgsTy& v) const {
        size_t hash = 0;
        
        for (auto &dt : v.dts)
            hash += dt.Hash();
        
        if (!v.has)
            return hash;
        return hash;
    }
};

struct ArgsEqual {
    bool operator()(const CallArgsTy& a,
                    const CallArgsTy& b) const {
        // std::cout << "COMPARE "  << "\n";
        // print_dt_vec(a.dts);
        // print_dt_vec(b.dts);
        if (a.dts.size()!=b.dts.size()||a.has!=b.has)
            return false;
        if (a.template_ret.is_borrow!=b.template_ret.is_borrow)
            return false;
        if (a.self_obj_owned!=b.self_obj_owned)
            return false;

        for (int i=0;i<a.dts.size();++i) {
            if (a.dts[i].Compare(b.dts[i],false)>0) {
                return false;
            }
            if(a.dts[i].is_own!=b.dts[i].is_own)
                return false;
            if(a.dts[i].is_borrow!=b.dts[i].is_borrow)
                return false;
            if(a.dts[i].is_view!=b.dts[i].is_view)
                return false;
            if(a.dts[i].HasSmem()!=b.dts[i].HasSmem())
                return false;
        }

        if (!a.has)
            return true;
        return false;
    }
};





struct DimSlice {
    std::unique_ptr<ExprAST> start, end;
    bool is_slice;
};
bool has_slice(std::vector<DimSlice> &indices);

class IndexExprAST : public ExprAST {
  public:
    int Size;
    std::vector<DimSlice> Idxs;
    std::string idx_slice_or_query = "idx";

    IndexExprAST(std::vector<DimSlice>);

    Value *codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
    int size() {
      return Size;
    }
    void Checks() override;
}; 


  
  
/// NumberExprAST - Expression class for numeric literals like "1.0".
class NumberExprAST : public ExprAST {
  public:
    bool IsInf=false;
    float Val;
    NumberExprAST(float Val); 
  Value *codegen(Value *scope_struct) override;
  void SetIsInf(bool);
}; 
  
class IntExprAST : public ExprAST {
  public:
    bool IsInf=false;
    int64_t Val;
    IntExprAST(int64_t Val); 
  Value *codegen(Value *scope_struct) override;
  void SetIsInf(bool);
}; 


class BoolExprAST : public ExprAST {
  bool Val;
  public:
    BoolExprAST(bool Val); 
  Value *codegen(Value *scope_struct) override;
}; 

  
class StringExprAST : public ExprAST {
  public:
    std::string Val;
    int MemId=OM_non_obj;
    StringExprAST(Parser_Struct*,std::string Val); 

  Value *codegen(Value *scope_struct) override;
  std::vector<int> GetMemId() override;
  void Checks();
};

class CharExprAST : public ExprAST {
  public:
    int Val;
    CharExprAST(int Val); 

  Value *codegen(Value *scope_struct) override;
};
  


class NullPtrExprAST : public ExprAST {
  public:
    NullPtrExprAST(); 
  Value *codegen(Value *scope_struct) override;
};

 



  


 
class LutLoExprAST : public ExprAST {
  public:
    LutLoExprAST(); 
  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
}; 
class LutHiExprAST : public ExprAST {
  public:
    LutHiExprAST(); 
  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
}; 
  

/// VarExprAST - Expression class for var/in
class VarExprAST : public ExprAST {

  public:
    std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
    
    std::string Type;
    VarExprAST(
        std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
        std::string Type);

  Value *codegen(Value *scope_struct) override;
};


class TupleExprAST : public VarExprAST {
  public:
    Data_Tree data_type;

    TupleExprAST(
      Parser_Struct *,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::string Type, Data_Tree data_type);

  Value *codegen(Value *scope_struct) override;
};

class ListExprAST : public VarExprAST {
  public:
    Data_Tree data_type;

    ListExprAST(
      Parser_Struct *,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::string Type, Data_Tree data_type);

  Value *codegen(Value *scope_struct) override;
};

class DictExprAST : public VarExprAST {
  public:
    Data_Tree data_type;

    DictExprAST(
      Parser_Struct *,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::string Type, Data_Tree data_type);

  Value *codegen(Value *scope_struct) override;
};



class UnkVarExprAST : public VarExprAST {
  public:
    std::vector<std::unique_ptr<ExprAST>> Notes;
    bool checked=false;
    std::vector<int> Memids, Ownedids;

    UnkVarExprAST(
      Parser_Struct *,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::string Type,
      std::vector<std::unique_ptr<ExprAST>> Notes);

  Value *codegen(Value *scope_struct) override;
  bool GetNeedGCSafePoint() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  void Checks() override;
  Data_Tree GetLayoutDT(Data_Tree dt, ExprAST*);
  void LayoutStride(Value *scope_struct,
            std::string varname, ExprAST* expr,
            Data_Tree dt);
};
  
  
  
class StrVecExprAST : public ExprAST {

  public:
    std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
    std::string Type;
    
    StrVecExprAST(
        std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
        std::string Type);

  Value *codegen(Value *scope_struct) override;
};



class NewTupleExprAST : public ExprAST {

  public:
    std::vector<std::unique_ptr<ExprAST>> Values;
    Data_Tree data_type;
    int Line;
    
    NewTupleExprAST(Parser_Struct*,
        std::vector<std::unique_ptr<ExprAST>> Values);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
};


class IntervalLoopExprAST : public ExprAST {

  public:
    Parser_Struct *parser_struct;
    std::vector<std::unique_ptr<ExprAST>> Starts, Ends, Body, VarNames;
    bool Check = false;
    
    IntervalLoopExprAST(
        Parser_Struct *parser_struct,
        std::vector<std::unique_ptr<ExprAST>> Starts,
        std::vector<std::unique_ptr<ExprAST>> Ends,
        std::vector<std::unique_ptr<ExprAST>> Body,
        std::vector<std::unique_ptr<ExprAST>> VarNames,
        uint64_t scope_depth, uint64_t control_stmt_id);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};

class NewVecExprAST : public ExprAST {

  public:
    std::vector<std::unique_ptr<ExprAST>> Values;
    std::string Type;
    int Line;
    bool is_parent_owned=false;
    
    NewVecExprAST(Parser_Struct*,
        std::vector<std::unique_ptr<ExprAST>> Values,
        std::string Type);

  std::vector<int> Memids;
  int OwnedId=OM_non_obj;
  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  void Checks() override;
  std::vector<int> GetMemId() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};

class NewDictExprAST : public ExprAST {

  public:
    std::vector<std::unique_ptr<ExprAST>> Keys, Values;
    std::string Type;
    
    NewDictExprAST(
        std::vector<std::unique_ptr<ExprAST>> Keys,
        std::vector<std::unique_ptr<ExprAST>> Values,
        std::string Type, Parser_Struct *);

  Value *codegen(Value *scope_struct) override;
};


class ObjectExprAST : public VarExprAST {

public:
  std::unique_ptr<ExprAST> Init;
  std::vector<bool> HasInit;
  std::vector<int> Memids, Ownedids;
  std::vector<std::vector<std::unique_ptr<ExprAST>>> Args;
  std::string ClassName;

  ObjectExprAST(
      Parser_Struct *parser_struct,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::vector<bool> HasInit,
      std::vector<std::vector<std::unique_ptr<ExprAST>>> Args,
      std::string Type,
      std::unique_ptr<ExprAST> Init, std::string ClassName);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};
  
  
   
  


  
  
class DataExprAST : public VarExprAST {
  public:
    std::vector<std::unique_ptr<ExprAST>> Notes;
    Data_Tree data_type;
    bool HasNotes, IsStruct, DtHasCreateFn, IsOwned, checked=false;
    std::string dt_type, create_fn; 
    std::vector<int> Memids, Ownedids;

    DataExprAST(
      Parser_Struct *,
      std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
      std::string Type, Data_Tree, bool, bool, bool,
      std::vector<std::unique_ptr<ExprAST>> Notes);

  Value *codegen(Value *scope_struct) override;
  bool GetNeedGCSafePoint() override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;

  void SetMemId();
  void SetMemId(std::unordered_map<int,ExprBranch> &map);
};



class MeminferExpr : public ExprAST {
  public:
  std::vector<std::unique_ptr<ExprAST>> v;
  int memTy=newTy;

  MeminferExpr(Parser_Struct *, std::vector<std::unique_ptr<ExprAST>>);
  Value *codegen(Value *scope_struct) override;
  void Checks();
};

class ArgsBasedExpr {
  public:
      virtual ~ArgsBasedExpr() = default;
  public:
      std::vector<std::unique_ptr<ExprAST>> Args;
      CallArgsTy CompiledArgsVec, CArgs;
      std::string BaseCallee, Callee;
      std::vector<std::tuple<int,int,std::string>> partialtakes;
};

class NewExprAST : public ExprAST, public ArgsBasedExpr {
  public:
    std::string DataName;
    std::unique_ptr<ExprAST> meminfer_expr=nullptr;
    bool is_high_level_obj=false, checked=false;
    Data_Tree data_type=Data_Tree("");
    int MemId=OM_non_obj, OwnedPoolOffset=-1, MemoryType=newTy,
        OwnedId=OM_non_obj, OwnedRetPoolOffset=-1;
    Value *ptr=nullptr;


    NewExprAST(
      Parser_Struct *, std::string,
      std::vector<std::unique_ptr<ExprAST>> Args, int memory_type=0,
      std::unique_ptr<ExprAST> meminfer_expr=nullptr);

  Value *codegen(Value *scope_struct) override;
  void SetUnitToNull(Value *scope_struct,Value*,std::string);
  Data_Tree GetDataTree(bool from_assignment=false) override;
  bool GetNeedGCSafePoint() override;
  int GetIsOwned() override;
  std::vector<int> GetMemId() override;
  void AllocPtr(Value *ptr);
  void Checks();
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};



  
class LibImportExprAST : public ExprAST {
  public:
    std::string LibName;
    bool IsDefault;

  LibImportExprAST(std::string, bool, Parser_Struct *); 

  Value *codegen(Value *) override;
};
  
  
   
 
  
class OwnedHolder {
  public:
    std::unordered_map<std::string,std::vector<std::tuple<Data_Tree, int, Value*>>> OwnedToClear;
    // std::vector<std::tuple<Data_Tree, int, Value*>> OwnedToClear;
    virtual ~OwnedHolder() = default;
  public:
    virtual void ClearOwned(Value*, Parser_Struct*, std::string, std::string);
    virtual void RegisterOwned(std::string, Data_Tree, int, Value*);
};
  
  
  

class LoopInterface {
  public:
    std::vector<std::string> assigned_vars, changed_vars;
    std::map<std::string, Value *> old_function_values;
    std::vector<std::unique_ptr<ExprAST>> Body;
    std::map<std::string,PHINode*> function_phi_values;
    std::unordered_map<std::string, Value*> old_ctakens_var;
    std::unordered_map<std::string, PHINode*> ctaken_phi_values;
    std::unordered_map<std::string,int> pre_memid, post_memid;
    // std::unordered_map<std::string,std::vector<std::tuple<Data_Tree, int, Value*>>> OwnedToClear;
    explicit LoopInterface(std::vector<std::unique_ptr<ExprAST>> Body)
      : Body(std::move(Body)) {}
    virtual ~LoopInterface() = default;
  public:
    virtual void GetEntryPHIs(Value*,
            std::string,
            std::string,std::string,
            BasicBlock*);
    virtual void SetPostFnMemId(Value *,std::string, std::string);

    virtual void GetLoopEntryMemId(Value *scope_struct);
    virtual void GetLoopLastMemId(Value *scope_struct);
    virtual void SetPHIs(std::string fn,std::string,
            BasicBlock *CurBB,
        const std::vector<BasicBlock *> &ContinueBB = {});
};

  


/// UnaryExprAST - Expression class for a unary operator.
class UnaryExprAST : public ExprAST {

public:
  int Opcode;
  std::unique_ptr<ExprAST> Operand;
  bool IsOppositeFn=false;
  UnaryExprAST(int Opcode, std::unique_ptr<ExprAST> Operand, Parser_Struct *);

  Value *codegen(Value *scope_struct) override;
  bool GetNeedGCSafePoint() override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  int GetIsOwned() override;
  std::vector<int> GetMemId() override;
};
  
  
/// BinaryExprAST - Expression class for a binary operator.
class BinaryExprAST : public ExprAST, public OwnedHolder {
  std::string cast_L_to="", cast_R_to="";
  Data_Tree L_dt, R_dt;
  std::string LType, RType;

public:
  std::string Elements, Operation="", BaseOperation;
  bool is_store_sugar=false, is_fused=false, IsCall=false, IsSpecialization=false, checked_alias=false;
  std::vector<std::tuple<std::unique_ptr<ExprAST>,
            std::string,Data_Tree>> DynamicArgs;
  std::vector<int> Memids;
  int OwnedId=OM_non_obj;
  std::unique_ptr<ExprAST> LHS, RHS;
  CallArgsTy CArgs;
  char Op;
  std::unordered_map<std::string,std::vector<std::tuple<int,int,std::string>>> partialtakes;
  BinaryExprAST(char Op, std::unique_ptr<ExprAST> LHS,
                std::unique_ptr<ExprAST> RHS, Parser_Struct *);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  bool GetNeedGCSafePoint() override;
  FnCompiledValues GetSubmitedCValues();
  void Checks() override;
  void SetCasts(bool);
  // void SetCValues(Parser_Struct *parser_struct);
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  int GetIsOwned() override;
  std::vector<int> GetMemId() override;
};


class ConstExprAST : public ExprAST {
public:
  std::string str;
  Data_Tree data_type;
  
  ConstExprAST(Parser_Struct *, std::string);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
};



class ViewExprAST : public ExprAST {
  Data_Tree data_type;
public:
  std::unique_ptr<ExprAST> LHS;
  std::unique_ptr<ExprAST> RHS;
  int MemId=OM_non_obj;
  bool has_R_cast=false;
  ViewExprAST(std::unique_ptr<ExprAST> LHS,
                std::unique_ptr<ExprAST> RHS, Parser_Struct *);
  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  void Checks() override;
  std::vector<int> GetMemId() override;
};







class Nameable : public ExprAST {
  public:
  std::vector<std::string> Expr_String = {};
  std::vector<int> Aliases;
  std::unique_ptr<Nameable> Inner=nullptr;
  int Depth=1;
  std::vector<int> Memids={OM_non_obj}, Ownedids={OM_non_obj};
  bool IsUnique=false,IsOwnedUnique=false,CanBeString=false,IsLeaf=true,Load_Last=true;
  bool checked=false, IsAttr=false;

  Nameable(Parser_Struct *);
  Nameable(Parser_Struct *, std::string, int);
  Nameable(Parser_Struct *, std::string, int, bool, bool);

  void AddNested(std::unique_ptr<Nameable>);


  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  Nameable *InnerMost();
  Nameable *Obj();

  int GetIsOwned() override;
  std::vector<int> GetMemId() override;
  bool GetIsView() override;
  std::optional<Value*> GetCtaken() override;  

  std::string GetLibCallee();
  std::unique_ptr<ExprAST> Copy();
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  void DispatchLastSeen(std::string);
  void SetAlias();
  void Checks();
};


class NameableRoot : public Nameable {
  public:
  
  NameableRoot(Parser_Struct *);

  Value *codegen(Value *scope_struct) override;
};


class NameableLLVMIRCall : public Nameable {
  public:
  bool FromLib=false;
  std::vector<std::unique_ptr<ExprAST>> Args;
  std::string Callee, ReturnType="";

  NameableLLVMIRCall(Parser_Struct *, std::unique_ptr<Nameable> Inner, std::vector<std::unique_ptr<ExprAST>> Args);


  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
};



class NameableCall : public Nameable, public OwnedHolder, public ArgsBasedExpr {
  bool checked=false;
  public:
  bool FromLib=false, is_nsk_fn=false, has_obj_overwrite, is_first_citizen=false;
  bool is_tile = false;
  int arg_type_check_offset=1, owned_ret_size=0; 
  int MemId=OM_non_obj, OwnedId=OM_non_obj, OwnedPoolOffset=-1, OwnedPoolCap=0;
  size_t hash=0;
  std::string ReturnType="";
  std::vector<Data_Tree> Types;
  CallArgsTy CompiledArgsVec;
  std::vector<std::tuple<std::unique_ptr<ExprAST>,
            std::string,Data_Tree>> DynamicArgs;

  NameableCall(Parser_Struct *, std::unique_ptr<Nameable> Inner, std::vector<std::unique_ptr<ExprAST>> Args, CallArgsTy);


  Value *codegen(Value *scope_struct) override;
  Value *codegen_append(Value *scope_struct);
  Value *codegen_reserve(Value *scope_struct);
  Value *codegen_tile(Value *scope_struct);
  Data_Tree GetDataTree(bool from_assignment=false) override;
  FnCompiledValues GetSubmitedCValues();
  bool GetNeedGCSafePoint() override;
  void Codegen_Dynamic_Args(Value*,std::vector<Value *> &ArgsV);
  void Checks() override;
  int GetIsOwned() override;
  std::vector<int> GetMemId() override;
  bool GetIsView() override;
  std::string GetName() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};


class NameableIdx : public Nameable, public OwnedHolder {
  public:
  std::unique_ptr<IndexExprAST> Idx;
  bool IsAppend=false, IsBracket=false, IsTile=false;

  NameableIdx(Parser_Struct *, std::unique_ptr<Nameable> Inner, std::unique_ptr<IndexExprAST> Idx, bool);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  Data_Tree GetLayoutDT(Data_Tree dt, bool from_assignment=false);
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  int GetIsOwned() override;
  std::string GetName() override;
  bool GetIsView() override;
  void Checks() override;
  std::vector<Value *> GetLayoutStrides(Value *ctx);
};







class PositionalArgExprAST : public ExprAST {
    public:
        std::string ArgName;
        std::unique_ptr<ExprAST> Inner;

        PositionalArgExprAST(Parser_Struct *, const std::string &, std::unique_ptr<ExprAST>);

    Value *codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
};










class NameableExprAST : public ExprAST {
  public:
  std::vector<std::string> Expr_String = {};
  std::unique_ptr<NameableExprAST> Inner_Expr;
  std::string Name="";
  bool End_of_Recursion=false, skip=false, IsLeaf=true, Load_Last=true, From_Self=false;
  int height=1;
  NameableExprAST();

  Value *codegen(Value *scope_struct) override;
};




class VariableListExprAST : public ExprAST {
    public:
        std::vector<std::unique_ptr<Nameable>> ExprList;
        VariableListExprAST(std::vector<std::unique_ptr<Nameable>> ExprList); 

    Value *codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
};

class EmptyStrExprAST : public NameableExprAST {
  
  public:
    EmptyStrExprAST();
    Value *codegen(Value *scope_struct) override;
};


class SelfExprAST : public NameableExprAST {
  
  public:
    SelfExprAST();
    Value *codegen(Value *scope_struct) override;
};


  





void Print_Names_Str(std::vector<std::string>);

class NestedVariableExprAST : public ExprAST {
  
  public:
    std::unique_ptr<NameableExprAST> Inner_Expr;
    bool Load_Val = true;
    
    NestedVariableExprAST(std::unique_ptr<NameableExprAST>, Parser_Struct *, std::string, Data_Tree);

    Value *codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
};

class NestedCallExprAST : public ExprAST {
  std::unique_ptr<NameableExprAST> Inner_Expr;
  std::string Callee;
  std::vector<std::unique_ptr<ExprAST>> Args;

  public:
    NestedCallExprAST(std::unique_ptr<NameableExprAST> Inner_Expr, std::string Callee, Parser_Struct *parser_struct,
                            std::vector<std::unique_ptr<ExprAST>> Args);
    Value *codegen(Value *scope_struct) override;
};
  
  

  

class RetExprAST : public ExprAST {

  public:
    std::vector<std::unique_ptr<ExprAST>> Vars;
    Data_Tree return_expected_type, returning_type;
    
    RetExprAST(std::vector<std::unique_ptr<ExprAST>> Vars, Parser_Struct *);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};


struct fn_descriptor {
  std::string Name, Return;
  std::vector<std::string> ArgTypes, ArgNames;
  fn_descriptor(const std::string &, const std::string &);
};

class ClassExprAST : public ExprAST {
  public:
    std::string Name;
    std::vector<fn_descriptor> Functions;

    ClassExprAST(Parser_Struct *, const std::string &, const std::vector<fn_descriptor> &);

    Value *codegen(Value *scope_struct) override;
    
    // nlohmann::json toJSON() override;

    // Data_Tree GetDataTree(bool from_assignment=false) override;
};



class GCSafePointExprAST : public ExprAST {
  public:

  GCSafePointExprAST(Parser_Struct *); 

  Value *codegen(Value *) override;
};


/// IfExprAST - Expression class for if/then/else.
class IfExprAST : public ExprAST, public OwnedHolder {
    std::map<std::string,AllocaInst *> old_allocas;
    std::map<std::string,Value *> old_values;
    std::unordered_map<int,Value*> prev_ctakens;
    std::unordered_map<std::string,Value*> prev_ctakens_vars;


  public:
    int base_memid;
    std::unique_ptr<ExprAST> Cond;
    std::unordered_map<std::string, int> pre_memid, then_memid, else_memid;
    std::vector<std::unique_ptr<ExprAST>> Then, Else;
    IfExprAST(Parser_Struct *,
              std::unique_ptr<ExprAST> Cond,
              std::vector<std::unique_ptr<ExprAST>> Then,
              std::vector<std::unique_ptr<ExprAST>> Else,
              uint64_t scope_depth, uint64_t control_stmt_id, uint64_t branch_id);

  Value *codegen(Value *scope_struct) override;
  Value *codegen_from_loop(Value *, BasicBlock *, BasicBlock *, BasicBlock *,
                std::map<std::string, Value*> &break_values_snapshot,
                std::vector<BasicBlock *> &BreakBB,
                std::vector<BasicBlock *> &ContinueBB);
  void CheckCtakens(Value*,std::string,BasicBlock*,BasicBlock*,
          std::unordered_map<int,Value*>,std::unordered_map<int,Value*>,
          std::unordered_map<std::string,Value*>,std::unordered_map<std::string,Value*>);
  void SetPartialCtaken(std::map<std::string,std::vector<int>> &set_block,
                    std::string,std::string fn);

  void GetBodyPartials(Value *scope_struct,std::string,
        std::vector<std::unique_ptr<ExprAST>> &_Body,
        std::map<std::string,std::vector<int>>&);

  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void SnapshotEnv(std::string fn);
  void RestoreEnv(std::string fn);
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  void Checks() override;
};


  
/// ForExprAST - Expression class for for.
class ForExprAST : public ExprAST, public LoopInterface, public OwnedHolder {
  public:
    std::string VarName;
    std::unique_ptr<ExprAST> Start, End, Step;
    ForExprAST(const std::string &VarName, std::unique_ptr<ExprAST> Start,
              std::unique_ptr<ExprAST> End, std::unique_ptr<ExprAST> Step,
              std::vector<std::unique_ptr<ExprAST>> Body,
              Parser_Struct *,
              uint64_t scope_depth, uint64_t control_stmt_id);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};

/// ForExprAST - Expression class for for.
class ForInExprAST : public ExprAST, public LoopInterface, public OwnedHolder {
  std::string VarName;
  std::unique_ptr<ExprAST> Vec;

  public:
    ForInExprAST(const std::string &VarName, std::unique_ptr<ExprAST> Vec,
              std::vector<std::unique_ptr<ExprAST>> Body,
              Parser_Struct *,
              uint64_t scope_depth, uint64_t control_stmt_id);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};

class ForEachExprAST : public ExprAST, public OwnedHolder {
  std::string Type, VarName;
  std::unique_ptr<ExprAST> Obj;

  public:
    std::vector<std::unique_ptr<ExprAST>> Body;
    ForEachExprAST(const std::string &Type,
              const std::string &,
              std::unique_ptr<ExprAST> Obj,
              std::vector<std::unique_ptr<ExprAST>> Body,
              Parser_Struct *,
              uint64_t scope_depth, uint64_t control_stmt_id);

  Value *codegen(Value *scope_struct) override;
  void codegen_1obj(Value *scope_struct, Value *, std::string,
          std::string attr_name,
          Value *, Function*);
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};


/// WhileExprAST - Expression class for while.
class WhileExprAST : public ExprAST, public LoopInterface, public OwnedHolder {
  std::unique_ptr<ExprAST> Cond;

  public:
    WhileExprAST(std::unique_ptr<ExprAST> Cond,
            std::vector<std::unique_ptr<ExprAST>> Body,
            Parser_Struct *,
            uint64_t scope_depth, uint64_t control_stmt_id);

  Value* codegen(Value *scope_struct) override;
  void SetCValues(Parser_Struct *) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};
  

class BreakExprAST : public ExprAST {
  public:
    BreakExprAST();
  Value *codegen(Value *scope_struct) override;
};
class ContinueExprAST : public ExprAST {
  public:
    ContinueExprAST();
  Value *codegen(Value *scope_struct) override;
};


class ExitCheckExprAST : public ExprAST {

  public:
    ExitCheckExprAST();

  Value* codegen(Value *scope_struct) override;
};


class ChannelExprAST : public ExprAST {

  public:
    ChannelExprAST(Parser_Struct *, Data_Tree, std::string, bool isSelf=false);

  Value* codegen(Value *scope_struct) override;
};




class AsyncImpl {
    public:
        virtual ~AsyncImpl() = default;
         
        virtual void GetInnerVars(Value *scope_struct,
                    Parser_Struct *parser_struct,
                    int tid,
                    std::vector<std::unique_ptr<ExprAST>> &Body);

        std::vector<std::tuple<std::string,llvm::Type*,Value*>> Vars;
        StructType *async_st;
        Value *async_ctx;
        int async_st_size=0;
};


class AsyncFnPriorExprAST : public ExprAST {

  public:
    AsyncFnPriorExprAST();

  Value* codegen(Value *scope_struct) override;
  void SetCValues(Parser_Struct *) override;
};

class SpawnExprAST : public ExprAST, public AsyncImpl {
  std::vector<std::unique_ptr<ExprAST>> Body;

  public:
    SpawnExprAST(std::vector<std::unique_ptr<ExprAST>> Body, Parser_Struct *parser_struct);

  Value* codegen(Value *scope_struct) override;
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};




  
/// AsyncExprAST - Expression class for async.
class AsyncExprAST : public ExprAST, public AsyncImpl {
  std::vector<std::unique_ptr<ExprAST>> Body;

  public:
    AsyncExprAST(std::vector<std::unique_ptr<ExprAST>> Body, Parser_Struct *parser_struct);

  Value* codegen(Value *scope_struct) override;
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};



/// FinishExprAST - Expression class for finish/async.
class FinishExprAST : public ExprAST {
  std::vector<std::unique_ptr<ExprAST>> Bodies;
  std::vector<bool> IsAsync;

  public:
    FinishExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies,
                  std::vector<bool> IsAsync);


  Value* codegen(Value *scope_struct) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};


class AsyncsExprAST : public ExprAST, AsyncImpl {
  std::vector<std::unique_ptr<ExprAST>> Body;
  std::unique_ptr<ExprAST> Count;

  public:
    AsyncsExprAST(std::vector<std::unique_ptr<ExprAST>> Body, std::unique_ptr<ExprAST> Count, Parser_Struct *parser_struct);

  Value* codegen(Value *scope_struct) override;
  void Checks() override;
  void SetCValues(Parser_Struct *) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};
  


class IncThreadIdExprAST : public ExprAST {
  public:
    IncThreadIdExprAST();
  Value* codegen(Value *scope_struct) override;
};
  
  /// LockExprAST
class LockExprAST : public ExprAST {
  std::vector<std::unique_ptr<ExprAST>> Bodies;
  std::string Name;

  public:
    LockExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies,
                std::string Name);


  Value* codegen(Value *scope_struct) override;
  void Checks() override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
};


class ReduceExprAST : public ExprAST {

public:
  std::unique_ptr<ExprAST> LHS;
  std::string fn, functional_type;
  char Op;
  ReduceExprAST(Parser_Struct *, std::unique_ptr<ExprAST> LHS, char Op, std::string functional_type);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  void Checks() override;
};

class LambdaExprAST : public ExprAST {

public:
  std::unique_ptr<ExprAST> Body;
  std::vector<std::string> Args;
  std::vector<Data_Tree> ArgsType;
  std::string lambda_fn;
  LambdaExprAST(Parser_Struct *, std::string lambda_fn, std::vector<std::string> Args);

  Value *codegen(Value *scope_struct) override;
  // Data_Tree GetDataTree(bool from_assignment=false) override;
};


class MapitExprAST : public ExprAST {

public:
  bool Check = false;
  std::unique_ptr<LambdaExprAST> Lambda;
  std::unique_ptr<ExprAST> LHS;
  std::string fn="";
  MapitExprAST(Parser_Struct *, std::unique_ptr<ExprAST> LHS, std::unique_ptr<LambdaExprAST> Lambda);

  Value *codegen(Value *scope_struct) override;
  Data_Tree GetDataTree(bool from_assignment=false) override;
  void Checks() override;
};




class LayoutExprAST : public ExprAST {

public:
  Data_Tree dt;
  uint16_t type;
  std::vector<std::unique_ptr<CompiledArgs>> CArgs;
  bool smem;
  std::vector<std::unique_ptr<ExprAST>> Args;

  LayoutExprAST(Parser_Struct *, uint16_t type, std::vector<std::unique_ptr<CompiledArgs>>, std::vector<std::unique_ptr<ExprAST>>, bool);

  Value *codegen(Value *scope_struct) override;
  Value *codegen_ptr(Value *scope_struct, std::vector<Value*>&);
  Value *codegen_stack(Value *scope_struct, std::vector<Value*>&);
  Value *codegen_smem(Value *scope_struct, std::vector<Value*>&);
  Data_Tree GetDataTree(bool from_assignment=false) override;
  std::vector<Value *> GetStrides(Value *);
  Value *DimsProd();
};


class LaunchExprAST : public ExprAST {

public:
  std::unique_ptr<ExprAST> Grid, Block, Smem, Stream;
  std::vector<std::unique_ptr<ExprAST>> Args;
  CallArgsTy CompiledArgsVec;
  FnCompiledValues CompiledArgs;
  std::string fn_name;

  LaunchExprAST(Parser_Struct *, std::unique_ptr<ExprAST>, std::unique_ptr<ExprAST>, std::unique_ptr<ExprAST>, std::unique_ptr<ExprAST>, std::vector<std::unique_ptr<ExprAST>>, CallArgsTy CompiledArgsVec, std::string);

  Value *codegen(Value *scope_struct) override;
  void Checks() override;
};




class SplitParallelExprAST : public ExprAST {
  std::unique_ptr<ExprAST> Inner_Vec;

  public:
    SplitParallelExprAST(std::unique_ptr<ExprAST> Inner_Vec);
    Value* codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
};

class SplitStridedParallelExprAST : public ExprAST {
  std::unique_ptr<ExprAST> Inner_Vec;

  public:
    SplitStridedParallelExprAST(std::unique_ptr<ExprAST> Inner_Vec);
    Value* codegen(Value *scope_struct) override;
    Data_Tree GetDataTree(bool from_assignment=false) override;
};




class MainExprAST : public ExprAST {
  public:
  std::vector<std::unique_ptr<ExprAST>> Bodies;
  bool checked=false;
    MainExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies);


  Value* codegen(Value *scope_struct) override;
  void Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut=false) override;
  void TraversePost(const std::function<void(ExprAST*)>& fn) override;
  void Checks();
};


class TemplateAST {  
public:
    std::string BaseName, Name, Class, Method;
    int version=0;
    bool IsOperator=false;

    Parser_Struct *parser_struct;
    Data_Tree ReturnType;
    CallArgsTy CArgs;

    std::vector<std::string> Args;
    std::vector<Data_Tree> Types;

    TemplateAST(Parser_Struct *parser_struct, const std::string &Name, Data_Tree ReturnType,
          std::vector<std::string> Args,
          std::vector<Data_Tree> Types, bool is_op);
  
};

class PrototypeAST {  
    public:
    std::string BaseName, Name, Class, Method;
    int version=0, Line=-1;
    bool got_smem=false;
  
    unsigned Precedence; // Precedence if a binary op.
  
      bool IsOperator=false, is_generic=false;
      Parser_Struct *parser_struct;
      Data_Tree ReturnType;
      CallArgsTy CArgs;
      std::vector<std::string> Args;
      std::vector<Data_Tree> Types;

      PrototypeAST(Parser_Struct *parser_struct, const std::string &Name, Data_Tree ReturnType,
                  const std::string &Class, const std::string &Method,
                  std::vector<std::string> Args,
                  std::vector<Data_Tree> Types,
                  bool IsOperator = false, unsigned Prec = 0, bool overwrite=false);

      PrototypeAST(Parser_Struct *,
                  const std::string &,
                  const std::string &,
                  CallArgsTy, CallArgsTy &,
                  std::vector<std::tuple<std::unique_ptr<ExprAST>,
                        std::string,Data_Tree>> &
                  );
  
    Function *codegen(std::vector<std::unique_ptr<Arg_Pair>> *dynamic_args=nullptr);
    const std::string &getName() const; 
    const std::string &getClass() const; 
    const std::string &getMethod() const; 
  
    
    void SetDefaultArgs(std::vector<std::unique_ptr<ExprAST>> Inits);
    void CheckSmem(std::vector<llvm::Type *> &);
    void SetOp(int);
    void SetDefaultArgs(std::vector<Data_Tree>);
  
    unsigned getBinaryPrecedence() const; 
};


struct CompiledArgs {
    Data_Tree dt;
    std::string name;
    std::unique_ptr<ExprAST> expr;
    CompiledArgs(Data_Tree, std::string, std::unique_ptr<ExprAST> expr=nullptr);
};

struct Arg_Pair {
    Data_Tree dt;
    std::string name;
    std::unique_ptr<Nameable> expr=nullptr;
    Arg_Pair(Data_Tree, std::string, std::unique_ptr<Nameable>);
    Arg_Pair(Data_Tree, std::string);
};


// void MakeTemplate();



int SetFnVersion(std::string fn, CallArgsTy CArgs, bool overwrite=false);
std::string GetFnVersion(Parser_Struct *parser_struct, std::string fn, CallArgsTy CArgs, bool &found, bool accept_layout=true, bool match_own=true);
void FnNotFound(Parser_Struct *parser_struct, int Line, std::string fn, CallArgsTy CArgs);
std::string GenTemplate(Parser_Struct *parser_struct, std::string fn,
                        CallArgsTy CArgs, bool &found, bool is_op=false);
void TemplateSolveCompiledArgs(std::string Callee, std::string base_callee);

void FunctionChecks(std::string);


extern std::vector<std::string> fn_called;

extern std::unordered_map<std::string,std::vector<std::unique_ptr<CompiledArgs>>> Fn_Compiled_Args;

extern std::unordered_map<std::string, std::unordered_map<std::string, int>> function_owns, fn_memid, fn_arg_memid;
extern std::unordered_map<std::string, std::unordered_map<std::string, std::unordered_map<int, int>>> fn_cond_memid;
extern std::unordered_map<std::string, std::vector<int>> function_escapes, function_callee_escapes;

extern std::unordered_map<std::string,
       std::unordered_map<int,
            std::vector<ExprBranch>>> fn_borrows;

extern std::unordered_map<std::string,std::vector<int>> fn_borrow_views;


extern std::unordered_map<std::string,
       std::vector<int>> fn_conditional_created_memid;



extern std::unordered_map<std::string,
       std::unordered_map<int,int>> fn_borrows_c, fn_escape_to_memid;


extern std::unordered_map<std::string,
       std::vector<std::tuple<int,int,int>>> fn_bad_borrows;

extern std::unordered_map<std::string,
       std::unordered_map<int,ExprBranch>> fn_memid_to_branch;

extern std::unordered_map<std::string,
       std::unordered_map<int,ExprAST*>>
                    fn_memid_to_lastseen, fn_conditional_stmt, fn_loop_stmt;


extern std::unordered_map<std::string,
       std::vector<int>> fn_borrows_incomplete;



extern std::unordered_map<std::string,std::vector<int>> fn_views;
extern std::unordered_map<std::string,std::vector<std::string>> fn_class_views;


extern std::unordered_map<std::string, int> function_own_ret_count, fn_with_owned_ret, fn_with_pool;

extern std::vector<std::string> ConditionalsQueue;

extern std::unordered_map<std::string, std::unordered_map<int, Data_Tree>> fn_memid_to_dt;
extern std::unordered_map<std::string,int> fn_with_owned_self;


extern ExprBranch check_branch;
extern std::unordered_map<std::string, std::vector<std::string>> fn_deps;

extern std::unordered_map<std::string,std::unordered_map<int,ExprAST*>> fn_memid_to_expr;
extern std::unordered_map<std::string,std::unordered_map<int,int>> cstmt_parents;
extern std::unordered_map<std::string, std::vector<CallArgsTy>> FnVersion;
extern std::unordered_map<std::string, std::vector<CallArgsTy>> FnTemplates;
extern std::unordered_map<std::string,int> FnLastVersion;
extern std::unordered_map<std::string,std::unordered_map<int, int>> memid_to_ownedid;
extern std::unordered_map<std::string, std::vector<std::string>> ctor_init_vars, ctor_unnitialized;

extern std::unordered_map<std::string, std::unordered_map<int, std::vector<std::vector<int>>>> fn_memid_alias;
extern std::unordered_map<std::string,std::unordered_map<std::string, int>> fn_global_to_memid, fn_global_to_ownedid;

extern std::vector<std::string> fn_called_gpu;

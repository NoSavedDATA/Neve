

#include "expressions.h"
#include "llvm/IR/Value.h"


#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <execution>
#include <execinfo.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "codegen.h"
#include "include.h"
#include "../runtime/compiler_frontend/parser_struct.h"
#include "../runtime/data_types/data_tree.h"
#include "logging.h"
#include "modules.h"
#include "ownership/lifetime.h"
#include "parser.h"


using namespace llvm;
namespace fs = std::filesystem;



std::vector<std::string> imported_libs,fn_called;
std::map<std::string, std::vector<std::string>> lib_submodules;

std::unordered_map<std::string, std::vector<CallArgsTy>> FnVersion;
std::unordered_map<std::string,int> FnLastVersion;
std::unordered_map<std::string,std::unordered_map<int,int>> cstmt_parents;

std::unordered_map<std::string, std::unordered_map<int, Data_Tree>> fn_memid_to_dt;

std::unordered_map<std::string, std::vector<CallArgsTy>> FnTemplates;


std::unordered_map<std::string, std::unordered_map<std::string, int>> function_owns, fn_memid, fn_arg_memid;


std::unordered_map<std::string, std::unordered_map<int, std::vector<std::vector<int>>>> fn_memid_alias;

std::unordered_map<std::string,std::vector<int>> fn_borrow_views;


std::unordered_map<std::string,std::unordered_map<std::string, int>> fn_global_to_memid, fn_global_to_ownedid;



std::unordered_map<std::string, std::vector<std::string>> ctor_init_vars, ctor_unnitialized;

std::unordered_map<std::string, std::vector<std::string>> fn_deps;
std::unordered_map<std::string, std::vector<int>> function_escapes, function_callee_escapes;
std::unordered_map<std::string,
       std::unordered_map<int,int>> fn_borrows_c, fn_escape_to_memid;
std::unordered_map<std::string,
       std::vector<std::tuple<int,int,int>>> fn_bad_borrows;
std::unordered_map<std::string, std::unordered_map<int, std::vector<ExprBranch>>> fn_borrows;
std::unordered_map<std::string,int> function_own_ret_count, fn_retscount, fn_with_owned_ret, fn_with_pool;

std::unordered_map<std::string,std::unordered_map<int, int>> memid_to_ownedid;

std::unordered_map<std::string,
       std::vector<int>> fn_borrows_incomplete, fn_conditional_created_memid;

std::unordered_map<std::string,
       std::unordered_map<int,ExprBranch>> fn_memid_to_branch;

std::unordered_map<std::string,
    std::unordered_map<std::string,
       std::unordered_map<int,ExprBranch>>> fn_memid_attr_to_branch;

std::unordered_map<std::string,std::unordered_map<int,ExprAST*>> fn_memid_to_expr;

std::unordered_map<std::string,
       std::unordered_map<int,ExprAST*>>
                    fn_memid_to_lastseen, fn_conditional_stmt, fn_loop_stmt;

std::vector<std::string> fn_called_gpu;
std::unordered_map<std::string,std::vector<int>> fn_views;
std::unordered_map<std::string,std::vector<std::string>> fn_class_views;

std::unordered_map<std::string,std::vector<int>> fn_rets;
std::unordered_map<std::string,int> fn_with_owned_self;

std::vector<std::tuple<FunctionAST *,
       std::unique_ptr<PrototypeAST>,
       Parser_Struct*,
       std::string, std::string,bool>> generics_fn;

ExprBranch check_branch=ExprBranch();


ExprBranch::ExprBranch() {}
ExprBranch::ExprBranch(uint16_t memid) : memid(memid) {}
ExprBranch::ExprBranch(int memid) : memid(memid) {}
ExprBranch::ExprBranch(uint16_t depth, uint16_t cstmt, uint16_t cap, uint16_t memid)
    : depth(depth), cstmt(cstmt), cap(cap), memid(memid) {}


uint64_t ExprBranch::pack64() {
    return ((uint64_t)depth << 48) | 
           ((uint64_t)cstmt << 32) | 
           ((uint64_t)cap << 16) | 
           ((uint64_t)memid);
}

bool ExprBranch::IsNull() {
    return depth==0&&cstmt==0&&cap==0&&memid==0;
}

bool ExprBranch::IsCstmtSkip() {
    return depth!=0||cstmt!=0||cap!=0||memid>2;
}

//===----------------------------------------------------------------------===//
// Abstract Syntax Tree (aka Parse Tree)
//===----------------------------------------------------------------------===//
void ExprAST::Checks() {}
void ExprAST::SetType(std::string Type) {
  this->Type=Type;
  this->ReturnType=Type;
}
Data_Tree ExprAST::GetDataTree(bool from_assignment) {
  return Data_Tree(this->Type);
}
void ExprAST::SetReturnType(std::string ReturnType) {
  this->ReturnType=ReturnType;
}

int ExprAST::GetBranchId() {
    return BranchId.cstmt;
}


void ExprAST::SetIsVarLoad(bool isVarLoad) {
  this->isVarLoad=isVarLoad;
}
bool ExprAST::GetIsVarLoad() {
  return isVarLoad;
}
bool ExprAST::GetIsView() {
  return false;
}
bool ExprAST::IsOwnableExpr() {
    return dynamic_cast<Nameable*>(this)!=nullptr
        ||dynamic_cast<NewVecExprAST*>(this)!=nullptr
        ||dynamic_cast<StringExprAST*>(this)!=nullptr;
}

bool ExprAST::GetNameSolveToLast() {
  return NameSolveToLast;
}
void ExprAST::SetNameSolveToLast(bool NameSolveToLast) {
  this->NameSolveToLast=NameSolveToLast;
}

void ExprAST::SetSelf(bool Self) {
  this->isSelf=Self;
}
bool ExprAST::GetSelf() {
  return isSelf;
}

void ExprAST::SetSolverIncludeScope(bool SolverIncludeScope) {
  this->SolverIncludeScope=SolverIncludeScope;
}
bool ExprAST::GetSolverIncludeScope() {
  return SolverIncludeScope;
}


bool ExprAST::IsSimpleVar() {
    if (dynamic_cast<NameableCall*>(this))
        return false;
    if (dynamic_cast<NameableIdx*>(this))
        return false;
    if (auto *stmt = dynamic_cast<Nameable*>(this))
        if (stmt->Depth==1)
            return true;
    return false;
}

void ExprAST::SetIsAttribute(bool Attribute) {
  this->isAttribute=Attribute;
}
bool ExprAST::GetIsAttribute() {
  return isAttribute;
}


void ExprAST::SetMemId() {
}
void ExprAST::SetMemId(std::unordered_map<int, uint64_t>&) {
}




void ExprAST::SetIsMsg(bool isMessage) {
  this->isMessage=isMessage;
}
bool ExprAST::GetIsMsg() {
  return isMessage;
}


void ExprAST::SetPreDot(std::string pre_dot) {
  this->_pre_dot=pre_dot;
}
std::string ExprAST::GetPreDot() {
  return _pre_dot;
}

std::string ExprAST::GetName() {
  return Name;
}
std::string NameableIdx::GetName() {
  return Inner->GetName();
}
std::string NameableCall::GetName() {
  return Inner->GetName();
}

void ExprAST::SetName(std::string Name) {
  this->Name=Name;
}


void ExprAST::SetIsVec(bool isVec) {
  this->isVec=isVec;
}
bool ExprAST::GetIsVec() {
  return isVec;
}


void ExprAST::SetIsList(bool isList) {
  this->isList=isList;
}
bool ExprAST::GetIsList() {
  return isList;
}



void SetCstmtParent(Parser_Struct *parser_struct,
        std::vector<std::unique_ptr<ExprAST>> &Body,
        int branchid) {
    for (auto &body : Body) {
        int cstmtid = body->BranchId.cstmt;
        if (cstmtid!=branchid) {
            cstmt_parents[parser_struct->fn()][cstmtid] = branchid;
        }
    }
}

void ExprSetBranch(ExprAST *expr, ExprBranch branch_id) {
    if (!expr->BranchId.IsCstmtSkip())
        expr->BranchId = branch_id;
    else if (expr->BranchId.memid<=2) {
        expr->BranchId.memid = branch_id.memid;
    }
}


bool ExprAST::GetNeedGCSafePoint() {
    return false;
}
bool BinaryExprAST::GetNeedGCSafePoint() {
    return (LHS->GetNeedGCSafePoint()||RHS->GetNeedGCSafePoint());
}

void SetMemidDT(std::string fn, int memid, Data_Tree dt) {
    fn_memid_to_dt[fn][memid] = dt;
}



int SetFnVersion(std::string fn, CallArgsTy CArgs, bool overwrite) {
    if (FnLastVersion.count(fn)==0||overwrite) {
        FnLastVersion[fn] = 1;
        CArgs.version = 0;
        CArgs.version_str = fn;
        if (overwrite)
            FnVersion[fn].clear();
        FnVersion[fn].push_back(CArgs);
        return 0;
    }
    FnLastVersion[fn]++;
    int id = FnLastVersion[fn];
    CArgs.version = id;
    CArgs.version_str = fn+"_"+std::to_string(id);
    FnVersion[fn].push_back(CArgs);
    return id;
}
void AddFnVersion(std::string fn, CallArgsTy CArgs, int idx) {
    if (FnLastVersion.count(fn)==0)
        LogErrorS(-1, "Can't AddFn " + fn + ". No previous version existed.");
    CArgs.version_str = (idx==0) ? fn : fn+"_"+std::to_string(idx);
    CArgs.version = idx;

    FnVersion[fn].push_back(CArgs);
}

bool MatchLayouts(Data_Tree &lhs, Data_Tree &rhs,
                  bool accept_layout) {
    if (lhs.Type!="layout")
        return true;
    if (!accept_layout&&lhs.Type=="layout")
        return false;
    if (lhs.HasSmem()!=rhs.HasSmem())
        return false;

    //
    // std::cout << "LHS " << "\n";
    // lhs.Print();
    // lhs.PrintTile();
    // bool _quit=false;
    

    int l_non_1_tiles=0, r_non_1_tiles=0;
    for(auto &tile : lhs.GetTile()) {
        if (tile!="1")
            l_non_1_tiles++;
        // if (tile=="1")
        //     _quit=true;
    }
    for(auto &tile : rhs.GetTile()) {
        if (tile!="1")
            r_non_1_tiles++;
        // if (tile=="1")
        //     _quit=true;
    }
    //
    // std::cout << "RHS " << "\n";
    // rhs.Print();
    // rhs.PrintTile();
    // std::cout << l_non_1_tiles << " | " << r_non_1_tiles << "\n";
    // if (_quit) {
    //     std::cout << "non 1 " << l_non_1_tiles << "\n";
    //     std::cout << "r size " << r_non_1_tiles << "\n";
    //
    //     // LogErrorS(-1, "OOO");
    //     // std::exit(0);
    // }

    if (l_non_1_tiles!=r_non_1_tiles)
        return false;
    // if (lhs.Nested_Data.size()!=rhs.Nested_Data.size())
    //     return false;
    if (lhs.Nested_Data[0].Type!=rhs.Nested_Data[0].Type)
        return false;
    return true;
}


bool CompareDTs(std::vector<Data_Tree> l, std::vector<Data_Tree> r, bool accept_layout=true, bool match_borrows=false) {
    // std::cout << "compare: " << "\n";
    // print_dt_vec(l);
    // print_dt_vec(r);

    if(l.size()!=r.size())
        return false;
    for (int i=0; i<l.size(); ++i) {
        // std::cout << "COMPARE" << "\n";
        // l[i].Print();
        // r[i].Print();

        if (l[i].Type=="any"||r[i].Type=="any")
            continue;
        if (match_borrows) {
            if (l[i].is_borrow!=r[i].is_borrow)
                return false;
            if (l[i].is_own!=r[i].is_own)
                return false;
            if (l[i].is_view!=r[i].is_view)
                return false;
        }
        // if (!accept_layout&&l[i].Type=="layout")
        //     return false;
        if (!MatchLayouts(l[i], r[i], accept_layout))
            return false;
        if (l[i].Compare(r[i],false)>0)
            return false;
    }
    return true;
}


bool CompareDTs(CallArgsTy cargs, CallArgsTy rcargs, bool accept_layout=true, bool match_borrows=false) {
    // std::cout << "compare: " << "\n";
    // print_dt_vec(cargs.dts);
    // print_dt_vec(rcargs.dts);

    if(match_borrows&&
       (cargs.template_ret.is_borrow!=rcargs.template_ret.is_borrow
       ||cargs.self_obj_owned!=rcargs.self_obj_owned))
        return false;
    std::vector<Data_Tree> l = cargs.dts;
    std::vector<Data_Tree> r = rcargs.dts;
    if(l.size()!=r.size())
        return false;
    for (int i=0; i<l.size(); ++i) {
        // std::cout << "COMPARE" << "\n";
        // l[i].Print();
        // r[i].Print();

        if (l[i].Type=="any"||r[i].Type=="any")
            continue;
        if (match_borrows) {
            if (l[i].is_borrow!=r[i].is_borrow)
                return false;
            if (l[i].is_own!=r[i].is_own)
                return false;
            if (l[i].is_view!=r[i].is_view)
                return false;
        }
        // if (!accept_layout&&l[i].Type=="layout")
        //     return false;
        if (!MatchLayouts(l[i], r[i], accept_layout))
            return false;
        if (l[i].Compare(r[i],false)>0)
            return false;
    }
    return true;
}


bool HandleGenericType(Parser_Struct *parser_struct,
        Data_Tree &dt, Data_Tree &templ_dt,
        std::unordered_map<std::string,Data_Tree> &generics_map,
        CallArgsTy &templ,
        FnCompiledValues &cvalues) {
    if (!templ_dt.is_generic)
        return false;

    std::string templ_type = templ_dt.Type;

    if (generics_map.count(templ_type)>0) {
        generics_map[templ_type].Print();
        if (dt.Compare(generics_map[templ_type])>0) {
            LogErrorS(-1, "Assigned 2 different values for a single generic type.");
            return true;
        }
    }
    templ_dt = GenericUnmangleType(dt, templ_dt);
    generics_map[templ_type] = templ_dt;
    return true;
}





void AssignGenericTree(Parser_Struct *parser_struct,
        Data_Tree &dt, Data_Tree &templ_dt,
        std::unordered_map<std::string,Data_Tree> &generics_map,
        CallArgsTy &templ,
        FnCompiledValues &cvalues) {

    if (templ_dt.Type=="layout")
        return;

    if (HandleGenericType(parser_struct, dt, templ_dt,
                      generics_map, templ, cvalues))
        return;

    // if(HandleLayoutGeneric(parser_struct, dt, templ_dt, templ, cvalues))
    //     return;

    for (int i=0; i<templ_dt.Nested_Data.size(); ++i) {
        if (templ_dt.Nested_Data[i].Type=="smem")
            continue;
        AssignGenericTree(parser_struct,
                          dt.Nested_Data[i], templ_dt.Nested_Data[i],
                          generics_map, templ, cvalues);
    }
}

void DeriveTypedGeneric(Data_Tree templ_dt, Data_Tree &ret_dt,
        std::unordered_map<std::string,Data_Tree> &generics_map) {

    if (generics_map.count(templ_dt.Type)>0)
        ret_dt = generics_map[templ_dt.Type].Type;
    else
        ret_dt.Type = templ_dt.Type;
    

    for (int i=0; i<ret_dt.Nested_Data.size(); ++i) {
        ret_dt.Nested_Data.push_back(Data_Tree(""));
        DeriveTypedGeneric(templ_dt.Nested_Data[i],
                           ret_dt.Nested_Data[i],
                           generics_map);
    }
}



bool HandleLayoutGeneric(Parser_Struct *parser_struct,
        Data_Tree &dt, Data_Tree &templ_dt,
        CallArgsTy &templ,
        FnCompiledValues &cvalues) {
    std::string templ_type = templ_dt.Type;

    if (!(templ_type!="layout"&&\
               !in_vec(templ_type, data_tokens) && !in_vec(templ_type, compound_tokens)&&\
               ClassSize.count(templ_type)==0))
        return false;

    // runtime (not comptime)
    if (parser_struct->cvalues.dts.count(dt.Type)==0) {
        if(templ.dyn_args_dict.count(templ_type)>0)
            return true;
        templ.dyn_args_dict[templ_type] = 1;
        // templ.dyn_args.push_back(
        //                         {dt.Type, templ_type,
        //                         data_typeVars[parser_struct->fn()][dt.Type]}
        //                     );
        return true;
    } else
        std::cout << "SKIP " << dt.Type << "=" << templ_type << "\n";

    // comptime
    std::string type = parser_struct->cvalues.dts[dt.Type].Type;
    if (type=="int")
        cvalues.AddInt(templ_type, parser_struct->cvalues.ints[dt.Type]);
    return true;
}

std::unique_ptr<ExprAST> NestedStrToExpr(Parser_Struct *parser_struct,
                        std::string type) {
    if (is_float(type)||is_int(type))
          return std::make_unique<IntExprAST>(std::stoi(type));
    else if (type=="") {
          LogErrorS(parser_struct->line,
                  "Unmatched layout parameter nested type.");
    } else {
        std::unique_ptr<Nameable> nameable =\
                    std::make_unique<Nameable>(
                        parser_struct,
                        type, 1);
        nameable->AddNested(std::make_unique<NameableRoot>(parser_struct));
        return std::move(nameable);
    }
}

void AssignLayoutTree(Parser_Struct *parser_struct,
        Data_Tree &dt, Data_Tree &templ_dt,
        std::string param_name,
        std::unordered_map<std::string,Data_Tree> &generics_map,
        CallArgsTy &templ,
        FnCompiledValues &cvalues,
        std::vector<std::tuple<std::unique_ptr<ExprAST>,
                std::string,Data_Tree>> &dyn_args,
        std::vector<std::tuple<std::string,std::string>> &tiles_queue) {

    if (dt.Type!="layout") return;


    std::vector<std::string> tiles = dt.GetTile();
    
    int i_tile=0;
    int i_param=1; // skip layout type
    bool seen_non_1=false;
    std::unique_ptr<ExprAST> prev_dim = nullptr;
    for (int i=1; i<dt.Nested_Data.size(); ++i) {
        std::string type = dt.Nested_Data[i].Type;
        if (type=="smem") continue;
        std::string tile = tiles[i_tile++];

        if (tile=="1") { // skip pure left ones, e.g <1,1,N> -> <N>
            if (!seen_non_1)
                continue;
        } else
            seen_non_1 = true;

        auto cur_dim = NestedStrToExpr(parser_struct,type);

        if (prev_dim) {
            cur_dim = std::make_unique<BinaryExprAST>('*', std::move(prev_dim), std::move(cur_dim), parser_struct);
        }


        if (tile!="1") { // then submit
            std::string param_type\
                = templ_dt.Nested_Data[i_param++].Type;

            dyn_args.push_back({std::move(cur_dim),
                    param_name+"_"+param_type,
                    Data_Tree("int")});
            tiles_queue.push_back({tile, param_type+"_tile"});
            prev_dim = nullptr;
        } else
            prev_dim = std::move(cur_dim);
    }
}


void AssignGenericTypes(Parser_Struct *parser_struct,
                CallArgsTy &cargs, CallArgsTy &templ,
                std::vector<std::tuple<std::unique_ptr<ExprAST>,
                        std::string,Data_Tree>> &dyn_args,
                FnCompiledValues &cvalues) {
    std::unordered_map<std::string,Data_Tree> generics_map;

    // args generic
    for (int i=0; i<templ.dts.size(); ++i)
        AssignGenericTree(parser_struct, cargs.dts[i], templ.dts[i], generics_map, templ, cvalues);

    // layouts stride & tile

    std::vector<std::tuple<std::string,std::string>> tiles_queue;

    for (int i=0; i<templ.dts.size(); ++i) {
        AssignLayoutTree(parser_struct, cargs.dts[i], templ.dts[i], templ.args[i], generics_map, templ, cvalues, dyn_args, tiles_queue);
    }

    std::vector<std::string> sent_tiles;
    for(auto &[tile_arg, param_tile_name] : tiles_queue) {
        if (in_vec(param_tile_name,sent_tiles)) continue;
        sent_tiles.push_back(param_tile_name);
        dyn_args.push_back({std::move(
                                NestedStrToExpr(parser_struct,
                                                tile_arg)),
                            param_tile_name,
                            Data_Tree("int")});
    }

    
    // return type generic
    if (templ.template_ret.HasGeneric()) {
        Data_Tree ret_dt = Data_Tree("");
        DeriveTypedGeneric(templ.template_ret, ret_dt, generics_map);
        templ.template_ret = ret_dt;
    }
}


std::vector<std::tuple<std::unique_ptr<ExprAST>,
    std::string,Data_Tree>> GetDynamicArgs(
                Parser_Struct *parser_struct, int Line,
                std::string fn,
                CallArgsTy CArgs,
                bool &found, bool must_find=true) {
    std::vector<std::tuple<std::unique_ptr<ExprAST>,
        std::string,Data_Tree>> dyn_args;
    int count=0;
    for (auto &tpair : Template_FnAST[fn]) {
        CallArgsTy templ = tpair.first;
        if (!CompareDTs(CArgs.dts, templ.dts, true, false))
            continue;
        // std::cout << "Handle fn " << fn << "\n";
        // print_dt_vec(CArgs.dts);
        // print_dt_vec(templ.dts);
        FnCompiledValues cvalues;
        AssignGenericTypes(parser_struct, CArgs,
                    templ, dyn_args, cvalues);
        return std::move(dyn_args);
    }

    if (!must_find)
        return {};

    int i=0;
    std::cout << "\nFound (GetDynamicArgs)" << "\n";
    for (auto &tpair : Template_FnAST[fn]) {
        if (i>3) {
            std::cout << "...\n";
            break;
        }
        print_dt_vec(tpair.first.dts);
    } 
    std::cout << "\nSent" << "\n";
    print_dt_vec(CArgs.dts);
    LogErrorS(Line, "Could not match arguments for "+fn);
    std::exit(0);
}



void GetExprLayoutTiles(
        std::string fn,
        Data_Tree dt,
        Data_Tree param_dt,
        std::vector<std::tuple<std::string,std::string,Data_Tree>> &dyn_args, 
        std::vector<std::string> &issued_tiles
    ) {
    if (dt.Type!="layout") return;

    std::vector<std::string> tiles = dt.GetTile();

    int c=0,i=0;
    for(auto &inner_dt : dt.Nested_Data) {
        if (i>=tiles.size()) return;
        if (c++==0) continue;
        std::string arg = inner_dt.Type;
        if (arg=="smem") continue;

        std::string param = param_dt.Nested_Data[c-1].Type;
        std::string param_tile = param+"_tile";
        std::string tile = tiles[i++];
        if (in_vec(param_tile, issued_tiles))
            continue;
        issued_tiles.push_back(param_tile);
        // dyn_args.push_back({tile, param_tile, Data_Tree("int")});
    }
}


void GetLayoutTiles(
        std::string fn,
        Data_Tree L_dt, Data_Tree R_dt,
        CallArgsTy CArgs,
        std::vector<std::tuple<std::string,std::string,Data_Tree>> &dyn_args
    ) {
    for (auto &tpair : Template_FnAST[fn]) {
        CallArgsTy templ = tpair.first;
        if (!CompareDTs(CArgs.dts, templ.dts, true, false))
            continue;
        std::vector<std::string> issued_tiles;
        GetExprLayoutTiles(fn, L_dt, templ.dts[0], dyn_args, issued_tiles);
        GetExprLayoutTiles(fn, R_dt, templ.dts[1], dyn_args, issued_tiles);
        return;
    }
    if (begins_with(fn, "layout"))
        LogErrorC(-1, "Cannot get layout for " + fn);
}

void GetLayoutTiles(
        std::string fn,
        std::vector<Data_Tree> Types,
        CallArgsTy CArgs,
        std::vector<std::tuple<std::string,std::string,Data_Tree>> &dyn_args
    ) {

    for (auto &tpair : Template_FnAST[fn]) {
        CallArgsTy templ = tpair.first;
        if (!CompareDTs(CArgs.dts, templ.dts, true, false))
            continue;

        std::vector<std::string> issued_tiles;
        for (int i=0; i<Types.size(); i++)
            GetExprLayoutTiles(fn, Types[i], templ.dts[i], dyn_args, issued_tiles);
        return;
    }
    if (begins_with(fn, "layout"))
        LogErrorC(-1, "Cannot get layout for " + fn);
}




std::string GetFnVersion(Parser_Struct *parser_struct, std::string fn, CallArgsTy CArgs, bool &found, bool accept_layout, bool match_owned) {
    found = true;


    int i=0;
    for (auto cargs : FnVersion[fn]) {
        // if (begins_with(fn, "layout_float_mult")) {
        //     std::cout << "FOUND FOR " << cargs.version_str << "\n";
        //     std::cout << " " << i << " | " << FnVersion[fn].size() << "\n";
        //     print_dt_vec(CArgs.dts);
        //     print_dt_vec(cargs.dts);
        //     bool eq = CompareDTs(cargs, CArgs, accept_layout, match_owned) && CArgs.cvalues==cargs.cvalues; 
        //     std::cout << "EQ? " << eq << "\n\n\n";
        // }
        if(CompareDTs(cargs, CArgs, accept_layout, match_owned) && CArgs.cvalues==cargs.cvalues) {
            return cargs.version_str;
        }
    }
    found = false;
    return fn;
}

std::string GenTemplate(Parser_Struct *parser_struct, std::string fn,
                        CallArgsTy CArgs, bool &found,
                        bool is_op) {

    FunctionAST *fn_ast=nullptr; 


    // std::cout << "\n\n\n-------\nGenTemplate " << parser_struct->fn() << " - " << fn << "\n";
    // std::cout << " " << Template_FnAST.count(fn)<< "\n";

    for (auto &tpair : Template_FnAST[fn]) {
        CallArgsTy t_templ = tpair.first;
        CallArgsTy templ = t_templ;

        if (ends_with(fn, "layout_float_mult")||begins_with(fn, "bar")) {
            std::cout << "compare " << fn << ": " << Template_FnAST[fn].size() << "\n";
            print_dt_vec(CArgs.dts);
            print_dt_vec(templ.dts);
        }

        if (!CompareDTs(CArgs, templ, true, true))
            continue;


        fn_ast = tpair.second;
        FnCompiledValues cvalues;
        std::vector<std::tuple<std::unique_ptr<ExprAST>,
            std::string,Data_Tree>> dyn_args;
        AssignGenericTypes(parser_struct, CArgs, templ,
                            dyn_args, cvalues);

        if (is_op) {
            std::cout << "\n\t\033[32mAS OP " << fn << "\033[0m\n\n";
            fn = templ.dts[0].Type + "_" + templ.dts[1].Type + "_" + fn;
        }

        std::string base_name = fn;
        int idx;
        if (FnLastVersion.count(fn)==0) {
            idx = 0;
            FnLastVersion[fn] = 1;
        } else
            idx = FnLastVersion[fn]++;
        fn = (idx==0) ? fn : fn+"_"+std::to_string(idx); 
        CArgs.version = idx;
        CArgs.version_str = fn;



        // std::cout << "\n\nassign for " << fn << "\n";
        // print_dt_vec(CArgs.dts);
        // print_dt_vec(templ.dts);
        // CArgs.template_ret.Print();
        // templ.template_ret.Print();


        if (fn!=base_name) {
            if (function_escapes.count(base_name)) {
                function_escapes[fn] = function_escapes[base_name];
                function_own_ret_count[fn] = function_own_ret_count[base_name];
            }
            // if (fn_borrows.count(base_name))
            //     fn_borrows[fn] = fn_borrows[base_name];
            // if (fn_escape_to_memid.count(base_name))
            //     fn_escape_to_memid[fn] = fn_escape_to_memid[base_name];
            if (fn_memid_to_dt.count(base_name))
                fn_memid_to_dt[fn] = fn_memid_to_dt[base_name];
            if (fn_memid_to_lastseen.count(base_name))
                fn_memid_to_lastseen[fn] = fn_memid_to_lastseen[base_name];
            if (fn_conditional_stmt.count(base_name))
                fn_conditional_stmt[fn] = fn_conditional_stmt[base_name];
            if (cstmt_parents.count(base_name))
                cstmt_parents[fn] = cstmt_parents[base_name];

            if(CArgs.self_obj_owned)
                fn_with_owned_self[fn]=1;
        }

        
        // CArgs.dyn_args = templ.dyn_args;
        CArgs.cvalues = cvalues;
        
        CArgs.args = templ.args;
        CArgs.template_ret = templ.template_ret;
        fn_ret_dt[fn] = CArgs.template_ret;


        int memid = *parser_struct->mem_id;
        int ownid = *parser_struct->owned_id;
        *parser_struct->mem_id = OM_start_offset;
        *parser_struct->owned_id = OM_start_offset;


        auto proto = std::make_unique<PrototypeAST>(parser_struct,
                        base_name, fn,
                        CArgs, templ, dyn_args);


        fn_ast->parser_struct->sfn(fn);
        fn_ast->parser_struct->base_name = base_name;






            for (auto &body : fn_ast->Body) {
                  body->Traverse([parser_struct, &fn](ExprAST *node) {
                      std::string prev_name;
                      node->Checks();
                  });
            }









        generics_fn.push_back({fn_ast, std::move(proto), parser_struct,
                            fn, base_name, CArgs.self_obj_owned});
        *parser_struct->mem_id = memid;
        *parser_struct->owned_id = ownid;

        // if (parser_struct->gpu>0) {
        //     int gpu = parser_struct->gpu;
        //     parser_struct->gpu = (kernel_fn.count(base_name)>0) ? 1 : 2;
        //     proto->codegen();
        //     parser_struct->gpu = gpu;
        // }



        
        found = true;
        return fn;
    }

    return fn;
}


bool MatchOwned(Parser_Struct *parser_struct,
        bool obj_owned,
        std::string Callee, CallArgsTy &CArgs) {

    bool has_owned=obj_owned;


    if (fn_arg_memid.count(Callee)==0&&!has_owned)
        return false;

    for (auto &dt : CArgs.dts)
      if (dt.is_own) {
          has_owned=true;
          break;
      }
    if (!has_owned)
      return false;


    bool has_borrow = false;
    std::vector<std::string> argnames;
    int i=0;
    for (auto &argname : fn_argnames[Callee]) {
        if (argname=="scope_struct")
            continue;
        argnames.push_back(argname);
        if (i>=CArgs.dts.size()) // todo: this break is skipping default args
            break;
    }
 
    CArgs.args = argnames;
    CArgs.self_obj_owned = obj_owned;
    CArgs.template_ret = fn_ret_dt[Callee];
    return true;
}


std::string SolveTemplate(Parser_Struct *parser_struct, int Line,
        bool is_inner_owned, std::string Callee, CallArgsTy &CArgs) {

  std::string base_callee = Callee;
  bool has_owned = MatchOwned(parser_struct, is_inner_owned, Callee, CArgs);


  bool found = true;
  Callee = GetFnVersion(parser_struct, Callee, CArgs, found,
                        true, !in_vec(Callee, native_fn));



  if (!found) {
      if (Template_FnAST.count(Callee)>0) {
        Callee = GenTemplate(parser_struct, Callee, CArgs, found);
      }

      if (!found && has_owned) {
        Template_FnAST[Callee][CArgs] = TheJIT->fn_map[Callee];
        Callee = GenTemplate(parser_struct, Callee, CArgs, found);
        // fn_called.push_back(Callee);
      }

      

      if (!found) {
          if (FnLastVersion.count(Callee)==0) {
                LogErrorS(Line, "Function " + Callee + " does not exist.");
          } else 
              FnNotFound(parser_struct, Line, Callee, CArgs);
      }
  }
  // FunctionChecks(base_callee);
  FunctionChecks(Callee);
  return Callee;
}


void TemplateSolveCompiledArgs(std::string Callee, std::string base_callee) {
  if (Callee!=base_callee && Fn_Compiled_Args.count(base_callee)>0) {
    std::vector<std::unique_ptr<CompiledArgs>> vec_copy;
    for (auto &val : Fn_Compiled_Args[base_callee])
        vec_copy.push_back(std::make_unique<CompiledArgs>(val->dt, val->name));
    
    Fn_Compiled_Args[Callee] = std::move(vec_copy);
  }
}

// nlohmann::json ExprAST::toJSON() {
//   nlohmann::json j;
//   return j;
// }
//
//

void ExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
}




void FinishExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Bodies) 
        expr->Traverse(fn);
}

void LockExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &body : Bodies)
        body->Traverse(fn);
}


void NewVecExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Values) 
        expr->Traverse(fn);
}

void IntervalLoopExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Body[0]->Traverse(fn);
}

void ForExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Start->Traverse(fn);
    End->Traverse(fn);
    Step->Traverse(fn);
    for (auto &expr : Body) 
        expr->Traverse(fn);
}

void IfExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    if (if_cut)
        return;
    Cond->Traverse(fn);
    auto prev_check_branch = check_branch;
    check_branch = ExprBranch(0,BranchId.cstmt,0,1);
    for (auto &expr : Then) 
        expr->Traverse(fn);
    check_branch = ExprBranch(0,BranchId.cstmt,0,2);
    for (auto &expr : Else) 
        expr->Traverse(fn);
    check_branch=prev_check_branch;
}


void ForInExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Vec->Traverse(fn);
    for (auto &expr : Body) 
        expr->Traverse(fn);
}

void ForEachExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Obj->Traverse(fn);
    for (auto &expr : Body) 
        expr->Traverse(fn);
}


void WhileExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Cond->Traverse(fn);
    for (auto &expr : Body)
        expr->Traverse(fn);
}

void AsyncExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Body)
        expr->Traverse(fn);
}

void AsyncsExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Body)
        expr->Traverse(fn);
}
void SpawnExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Body)
        expr->Traverse(fn);
}

void MainExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &expr : Bodies)
        expr->Traverse(fn);
}

void UnkVarExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &var : VarNames)
        var.second->Traverse(fn);
}
void DataExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &var : VarNames)
        var.second->Traverse(fn);
}
void BinaryExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    LHS->Traverse(fn);
    RHS->Traverse(fn);
}
void UnaryExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Operand->Traverse(fn);
}
void RetExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &var : Vars)
        var->Traverse(fn);
}

void ObjectExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
        if (!this->HasInit[i]) { // callee init
            if (!VarNames[i].second)
                continue;
            VarNames[i].second->Traverse(fn);
        }
    }
}

void Nameable::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    if (Depth>1)
        Inner->Traverse(fn);
}

void NameableIdx::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    Inner->Traverse(fn);
}

void NewExprAST::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &var : Args)
        var->Traverse(fn);
}

void NameableCall::Traverse(const std::function<void(ExprAST*)>& fn, bool if_cut) {
    fn(this);
    for (auto &var : Args)
        var->Traverse(fn);
    if (Depth>1)
        Inner->Traverse(fn);
}





void ExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    fn(this);
}


void NewExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : Args)
        var->TraversePost(fn);
    fn(this);
}
void NewVecExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : Values)
        var->TraversePost(fn);
    fn(this);
}

void FinishExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &expr : Bodies) 
        expr->TraversePost(fn);
    fn(this);
}
void LockExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &body : Bodies)
        body->TraversePost(fn);
    fn(this);
}

void IntervalLoopExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Body[0]->TraversePost(fn);
    fn(this);
}

void ForExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Start->TraversePost(fn);
    End->TraversePost(fn);
    Step->TraversePost(fn);
    for (auto &expr : Body) 
        expr->TraversePost(fn);
    fn(this);
}

void IfExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    auto prev_check_branch = check_branch;
    check_branch = ExprBranch(0,BranchId.cstmt,0,1);
    Cond->TraversePost(fn);
    for (auto &expr : Then) 
        expr->TraversePost(fn);
    check_branch = ExprBranch(0,BranchId.cstmt,0,2);
    for (auto &expr : Else) 
        expr->TraversePost(fn);
    check_branch = prev_check_branch;
    fn(this);
}


void ForInExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Vec->TraversePost(fn);
    for (auto &expr : Body) {
        expr->TraversePost(fn);
    }
    fn(this);
}

void ForEachExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Obj->TraversePost(fn);
    for (auto &expr : Body) {
        expr->TraversePost(fn);
    }
    fn(this);
}


void WhileExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Cond->TraversePost(fn);
    for (auto &expr : Body)
        expr->TraversePost(fn);
    fn(this);
}

void AsyncExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &expr : Body)
        expr->TraversePost(fn);
    fn(this);
}

void AsyncsExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &expr : Body)
        expr->TraversePost(fn);
    fn(this);
}
void SpawnExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &expr : Body)
        expr->TraversePost(fn);
    fn(this);
}

void MainExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &expr : Bodies)
        expr->TraversePost(fn);
    fn(this);
}

void UnkVarExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : VarNames)
        var.second->TraversePost(fn);
    fn(this);
}
void DataExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : VarNames)
        var.second->TraversePost(fn);
    fn(this);
}
void BinaryExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    LHS->TraversePost(fn);
    RHS->TraversePost(fn);
    fn(this);
}
void UnaryExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Operand->TraversePost(fn);
    fn(this);
}
void RetExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : Vars)
        var->TraversePost(fn);
    fn(this);
}

void ObjectExprAST::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
        if (!this->HasInit[i]) { // callee init
            if (!VarNames[i].second)
                continue;
            VarNames[i].second->TraversePost(fn);
        }
    }
    fn(this);
}

void Nameable::TraversePost(const std::function<void(ExprAST*)>& fn) {
    if (Depth>1)
        Inner->TraversePost(fn);
    fn(this);
}

void NameableIdx::TraversePost(const std::function<void(ExprAST*)>& fn) {
    Inner->TraversePost(fn);
    fn(this);
}


void NameableCall::TraversePost(const std::function<void(ExprAST*)>& fn) {
    for (auto &var : Args)
        var->TraversePost(fn);
    if (Depth>1)
        Inner->TraversePost(fn);
    fn(this);
}









 

void ExprAST::SetCValues(Parser_Struct *parser_struct) {
    if (!this->parser_struct||!parser_struct)
        return;
    this->parser_struct->cvalues = parser_struct->cvalues;
}


void ForExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body) 
        expr->SetCValues(parser_struct);
}

void ForInExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}

void ForEachExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}


void WhileExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}

void AsyncExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}

void AsyncsExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}
void SpawnExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
    for (auto &expr : Body)
        expr->SetCValues(parser_struct);
}

void AsyncFnPriorExprAST::SetCValues(Parser_Struct *parser_struct) {
    this->parser_struct->cvalues = parser_struct->cvalues;
}


void GetOutermostConditionalExpr(int cstmt, std::string fn_name, ExprAST *&expr, int tgt_branch) {

    if(cstmt==0||cstmt==tgt_branch)
        return;

    if (fn_conditional_stmt[fn_name].count(cstmt)>0)
        expr = fn_conditional_stmt[fn_name][cstmt];

    if (cstmt_parents.count(fn_name)>0) {
        if (cstmt_parents[fn_name].count(cstmt)>0)
            return GetOutermostConditionalExpr(
                    cstmt_parents[fn_name][cstmt],
                    fn_name, expr);
    }
}






CallArgsTy::CallArgsTy(std::vector<Data_Tree> dts) {
    for (auto &dt : dts) {
        if (dt.Type=="Scope_Struct")
            continue;
        this->dts.push_back(dt);
    }
}


CallArgsTy::CallArgsTy(std::vector<std::unique_ptr<ExprAST>> *exprs) {
    if (!exprs)
        return;
    for (auto &expr : *exprs) {
        Data_Tree dt = expr->GetDataTree();
        if (dt.Type=="Scope_Struct")
            continue;
        this->dts.push_back(dt);
    }
}



PrototypeAST::PrototypeAST(Parser_Struct *parser_struct,
              const std::string &BaseName,
              const std::string &fn,
              CallArgsTy CArgs, CallArgsTy &templ,
              std::vector<std::tuple<std::unique_ptr<ExprAST>,
                    std::string,Data_Tree>> &dyn_args
                )
      : BaseName(BaseName), Name(fn), CArgs(CArgs) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

    FnVersion[BaseName].push_back(CArgs);
    SetDefaultArgs(templ.dts);



    std::vector<std::string> layout_dyn_args;

    std::map<int,std::string> argmemid_to_name;
    int size = CArgs.args.size();
    for (int i=0; i<size; ++i) {
        std::string arg_name = CArgs.args[i];
        if (i>=templ.dts.size()) // positional args
            break;
        Data_Tree dt = templ.dts[i];
        data_typeVars[this->Name][arg_name] = dt;
        this->Args.push_back(arg_name);
        this->Types.push_back(dt);
        if (dt.is_own==ownTy)
          function_owns[fn][arg_name] = (*parser_struct->owned_id)++;


        // std::cout << "mini fn " << fn << " -- " << arg_name << "\n"; 
        // dt.Print();

        if (dt.IsFromArena()) {
          int memid = (*parser_struct->mem_id)++; 
          fn_memid[BaseName][arg_name] = memid;
          SetMemidDT(this->Name, memid, dt);
          fn_arg_memid[BaseName][arg_name] = memid;
          argmemid_to_name[memid] = arg_name;
          if (dt.is_view)
              fn_views[fn].push_back(memid);
        }


        // if (dt.Type=="layout") {
        // layout dims set by dyn_args
        // }
    }


    // LogBlue("generic: " + this->Name);
    for (auto &[_, name, dt] : dyn_args) {
        if (in_vec(name, layout_dyn_args))
            continue;
        // LogBlue("ADD LAYOUT ARG " + name);
        this->Args.push_back(name);
        this->Types.push_back(dt);
        data_typeVars[this->Name][name] = dt;
    }
    for (auto &[memid, param_memid, argname] : CArgs.partialtakes) {
        this->Args.push_back("__ctaken_" + std::to_string(param_memid));
        this->Types.push_back(Data_Tree("any"));
    }

    ReturnType = CArgs.template_ret;

    
    fn_ret_dt[this->Name] = CArgs.template_ret;


    parser_struct->memid_arg_offset=(this->Name=="__anon_expr")
        ? OM_start_offset : *parser_struct->mem_id;

    int ctx_offset = (parser_struct->gpu>0) ? 0 : 1;
    if (parser_struct->gpu==0) {
        this->Types.insert(this->Types.begin(), Data_Tree("Scope_Struct"));
        this->Args.insert(this->Args.begin(), "scope_struct");
    }


    int required_args = this->Args.size()-CArgs.partialtakes.size()-ctx_offset;
    Function_Required_Arg_Count[this->Name] = required_args; // Desconsider scope_struct
    Function_Arg_Count[this->Name] = required_args;
    fn_argnames[this->Name] = this->Args;

}




void FnNotFound(Parser_Struct *parser_struct, int Line, std::string fn, CallArgsTy CArgs) {
    std::cout << "\n\nFound implementations" << "\n";
    int i=0;
    for (auto cargs : FnVersion[fn]) {
        if (i++>3)
            break;
        std::cout << "\n" << cargs.version_str << "\n";
        print_dt_vec(cargs.dts);
    }
    if (i>3)
        std::cout << "...\n";
    std::cout << "\nsent:" << "\n";
    print_dt_vec(CArgs.dts);
    LogErrorS(Line, "Unmatched call args for " + fn);
}



inline void Semantic_Arguments_Check(Parser_Struct *parser_struct, int Line,
                                  std::vector<std::unique_ptr<ExprAST>> &Args,
                                  std::string fn_name,
                                  bool is_nsk_fn, int sent_args, int arg_offset=1) {
  bool is_vararg = in_vec(fn_name, vararg_methods);

  if (Function_Required_Arg_Count.count(fn_name)>0) {
      if (sent_args<Function_Required_Arg_Count[fn_name] && !is_vararg)
          LogErrorS(Line, "Passed " + std::to_string(sent_args) + " arguments to " + fn_name + ", but " + std::to_string(Function_Required_Arg_Count[fn_name]) + " are required.");
  }


  // -- Required Arguments -- //
  unsigned i, e;
  for (i = 0, e = Args.size(); i != e; ++i) {
    if (dynamic_cast<PositionalArgExprAST*>(Args[i].get()))
        break;
    Args[i]->Checks();
    Data_Tree data_type = Args[i]->GetDataTree();

    
    
    int tgt_arg = i + arg_offset;


    if(fn_argnames.count(fn_name)==0) {
        LogErrorS(Line, "Function " + fn_name + " does not require arguments.");
        return;
    }
    if(tgt_arg>=fn_argnames[fn_name].size()) {
        LogErrorS(Line, "Extrapolated " + fn_name + " arguments count. Sent at least: " + std::to_string(tgt_arg) + ", but expected " + std::to_string(fn_argnames[fn_name].size()));
        return;
    }


    if (!in_vec(fn_name, {"to_int", "to_bool",  "to_float", "printl", "print"})) { 

      if (Function_Arg_DataTypes.count(fn_name)>0) {   

        Data_Tree expected_data_type = Function_Arg_DataTypes[fn_name][fn_argnames[fn_name][tgt_arg]];



        int differences = expected_data_type.Compare(data_type);
        if (differences>0) { 
          int line = (!parser_struct) ? 0 : Line;
          std::cout << "Expected\n   ";
          expected_data_type.Print();
          std::cout << "\nPassed\n   ";
          data_type.Print();
          std::cout << "\n\n";
          LogErrorS(line, "Got an incorrect type for argument " + fn_argnames[fn_name][tgt_arg] + " of function " + fn_name + ".");
        } 
      }
    }
  }


  i = i + arg_offset-1;
  if (gpu_fn.count(fn_name)>0||gpu_ffi.count(fn_name))
      i++;
  // -- Add Default Arguments -- //
  if (Function_Arg_Count.count(fn_name)>0&&!is_vararg) {    
      for (; i<Args.size(); ++i) { // Positional Arguments
          auto PosArg = dynamic_cast<PositionalArgExprAST*>(Args[i].get());
          if(!PosArg)
            LogErrorS(Line, "Standard argument followed by positional argument.");
      }
  }
}




  
 
  
  /// NumberExprAST - Expression class for numeric literals like "1.0".
NumberExprAST::NumberExprAST(float Val) : Val(Val) {
  this->SetType("float");
} 
void NumberExprAST::SetIsInf(bool is_inf) {
    if (is_inf) {
        Val = std::numeric_limits<float>::max();
        IsInf = true;
    }
}


IntExprAST::IntExprAST(int64_t Val) : Val(Val) {
  this->SetType("int");
} 
void IntExprAST::SetIsInf(bool is_inf) {
    if (is_inf) {
        Val = std::numeric_limits<int32_t>::max();
        IsInf = true;
    }
}

Data_Tree ConstExprAST::GetDataTree(bool from_assignment) {
    return Data_Tree("int");
}

ConstExprAST::ConstExprAST(Parser_Struct *parser_struct, std::string str) : str(str) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
} 

LutLoExprAST::LutLoExprAST() {} 
LutHiExprAST::LutHiExprAST() {} 
Data_Tree LutLoExprAST::GetDataTree(bool from_assignment) {
    Data_Tree dt = Data_Tree("vec");
    dt.Nested_Data.push_back(Data_Tree("i8"));
    dt.Nested_Data.push_back(Data_Tree("32"));
    return dt;
} 
Data_Tree LutHiExprAST::GetDataTree(bool from_assignment) {
    Data_Tree dt = Data_Tree("vec");
    dt.Nested_Data.push_back(Data_Tree("i8"));
    dt.Nested_Data.push_back(Data_Tree("32"));
    return dt;
} 

BoolExprAST::BoolExprAST(bool Val) : Val(Val) {
  this->SetType("bool");
} 
  
  

  
StringExprAST::StringExprAST(Parser_Struct *parser_struct, std::string Val) : Val(Val) {
  this->SetType("str");
  this->parser_struct=parser_struct;
} 
void StringExprAST::Checks() {
    MemId = (*parser_struct->mem_id)++;
    fn_memid_to_expr[parser_struct->base_name][MemId] = this;
}
std::vector<int> StringExprAST::GetMemId() {
    return {MemId};
}

CharExprAST::CharExprAST(int Val) : Val(Val) {
  this->SetType("char");
} 
  

NullPtrExprAST::NullPtrExprAST() {
  this->SetType("nullptr");
} 

Data_Tree VariableListExprAST::GetDataTree(bool from_assignment) {

    Data_Tree data_type = Data_Tree("tuple");
    for (auto &expr : ExprList)
        data_type.Nested_Data.push_back(expr->GetDataTree());
    return data_type;
}

VariableListExprAST::VariableListExprAST(std::vector<std::unique_ptr<Nameable>> ExprList)
            : ExprList(std::move(ExprList)) {
  this->SetIsList(true);
} 

  


  

  
  
  
  
  
/// VarExprAST - Expression class for var/in
VarExprAST::VarExprAST(
    std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
    std::string Type)
    : VarNames(std::move(VarNames)), Type(Type) {}
  
  


NewTupleExprAST::NewTupleExprAST(
    Parser_Struct *parser_struct,
    std::vector<std::unique_ptr<ExprAST>> Values)
    : Values(std::move(Values)) {

    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}

Data_Tree NewVecExprAST::GetDataTree(bool from_assignment) {
    // data_type.Type = "tuple";
    // for (int i=1; i<Values.size(); i=i+2) {
    //     Data_Tree type = Values[i]->GetDataTree();
    //     data_type.Nested_Data.push_back(type);
    // }
    data_type = Data_Tree("array");
    data_type.Nested_Data.push_back(Values[0]->GetDataTree());

    return data_type;
}
void NewVecExprAST::Checks() {
  Data_Tree dt = GetDataTree();
  // if(!parser_struct)
  //     return;
  int memid = (*parser_struct->mem_id)++;
  fn_memid_to_expr[parser_struct->base_name][memid] = this;
  Memids.push_back(memid);
  SetMemidDT(parser_struct->fn(), memid, dt);
  if (!check_branch.IsNull())
    fn_conditional_created_memid[parser_struct->base_name].push_back(memid);
}

IntervalLoopExprAST::IntervalLoopExprAST(
        Parser_Struct *parser_struct,
        std::vector<std::unique_ptr<ExprAST>> Starts,
        std::vector<std::unique_ptr<ExprAST>> Ends,
        std::vector<std::unique_ptr<ExprAST>> Body,
        std::vector<std::unique_ptr<ExprAST>> VarNames,
        uint64_t scope_depth, uint64_t control_stmt_id)
        : Starts(std::move(Starts)), Ends(std::move(Ends)),
          VarNames(std::move(VarNames)) {

    // if (this->VarNames.size()==0)
    //     this->VarNames = {"i", "j", "k"};


    int loops = this->Starts.size();
    
    Parser_Struct *last_parser_struct = parser_struct;
    for (int i=loops-1; i>=0; --i) {
        std::string var_name = this->VarNames[i]->GetName();
        Parser_Struct *loop_parser_struct = last_parser_struct->Copy();

        // todo scope_depth is inversed
        loop_parser_struct->scope_depth++;
        last_parser_struct = loop_parser_struct;

        std::unique_ptr<Nameable> nameable = std::make_unique<Nameable>(last_parser_struct,
                                                                         var_name, 1);
        nameable->AddNested(std::make_unique<NameableRoot>(last_parser_struct));

        std::unique_ptr<ExprAST> EndCond = std::make_unique<BinaryExprAST>(
                '<', std::move(nameable),
                std::move(this->Ends[i]),
                last_parser_struct);


        std::vector<std::unique_ptr<ExprAST>> Loop;
        Loop.push_back(std::make_unique<ForExprAST>(
                var_name, std::move(this->Starts[i]),
                std::move(EndCond),
                std::make_unique<IntExprAST>(1),
                std::move(Body), loop_parser_struct,
                scope_depth, control_stmt_id
            ));
        Body = std::move(Loop);
    }
    this->Body = std::move(Body);

}

void IntervalLoopExprAST::Checks() {
    if (Check) return;
    Check = true;
  // typeVars[parser_struct->fn()][VarName] = Start->GetDataTree().Type;
  // data_typeVars[parser_struct->fn()][VarName] = Start->GetDataTree();
}
  
NewVecExprAST::NewVecExprAST(
    Parser_Struct *parser_struct,
    std::vector<std::unique_ptr<ExprAST>> Values,
    std::string Type)
    : Values(std::move(Values)), Type(Type) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->SetType(Type);
}


NewDictExprAST::NewDictExprAST(
    std::vector<std::unique_ptr<ExprAST>> Keys,
    std::vector<std::unique_ptr<ExprAST>> Values,
    std::string Type, Parser_Struct *parser_struct)
    : Keys(std::move(Keys)), Values(std::move(Values)), Type(Type)
{
  this->SetType(Type);
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
}
  
  
void ObjectExprAST::Checks() {
    for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
        std::string name = this->VarNames[i].first;

        Data_Tree dt;
        if(this->VarNames[i].second) {
            dt = this->VarNames[i].second->GetDataTree();
        } else
            dt = Data_Tree(ClassName);
        data_typeVars[parser_struct->fn()][name] = dt;

        if (this->HasInit[i]) { // callee init
          std::string create_fn = ClassName+"___init__";
          Semantic_Arguments_Check(this->parser_struct, Line, this->Args[i], create_fn, false, this->Args[i].size(), 1);
          FunctionChecks(create_fn);
        }  


        // Memid
        int memid=OM_non_obj, owned_id=OM_non_obj;
        if(this->VarNames[i].second) {
            this->VarNames[i].second->Checks();
            owned_id = this->VarNames[i].second->GetIsOwned();
            memid = this->VarNames[i].second->GetMemId()[0];
        }

        if (owned_id!=OM_non_obj) 
            function_owns[parser_struct->fn()][name] = owned_id;
        if (memid != OM_non_obj) {
            fn_memid[parser_struct->base_name][name] = memid;
            fn_memid_attr_to_branch[parser_struct->base_name][name][memid] \
                = ExprBranch(0,BranchId.cstmt,0,check_branch.memid);
          // std::cout << "attr " << name << " | " << memid << "\n";
            SetMemidDT(parser_struct->fn(), memid, Data_Tree(ClassName));
        }

        Memids.push_back(memid);
        Ownedids.push_back(owned_id);
    }
}

ObjectExprAST::ObjectExprAST(
    Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::vector<bool> HasInit,
  std::vector<std::vector<std::unique_ptr<ExprAST>>> Args,
  std::string Type,
  std::unique_ptr<ExprAST> Init, std::string ClassName)
  :  HasInit(std::move(HasInit)), Args(std::move(Args)), VarExprAST(std::move(VarNames), std::move(Type)), Init(std::move(Init)), ClassName(ClassName)
{
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

}



void Print_Names_Str(std::vector<std::string> names_vec) {


  if(names_vec.size()==0)
    return;
  if (names_vec.size() == 1) {
    std::cout << "\n\nName: " << names_vec[0] << "\n\n\n";
    return;
  }

  
  std::cout << "\n\nName 2 strs: ";
  for (int i=0; i<=names_vec.size()-2; ++i)
    std::cout << names_vec[i] << "."; 
  std::cout << names_vec[names_vec.size()-1] << "\n\n\n"; 
}


NameableExprAST::NameableExprAST() {}

SelfExprAST::SelfExprAST() {
  Expr_String = {"self"};
  End_of_Recursion=true;
  Name="self";
  height=1;
  From_Self=true;
}
EmptyStrExprAST::EmptyStrExprAST() {
  Expr_String = {};
  End_of_Recursion=true;
  height=0;
}




NestedCallExprAST::NestedCallExprAST(std::unique_ptr<NameableExprAST> Inner_Expr, std::string Callee, Parser_Struct *parser_struct,
  std::vector<std::unique_ptr<ExprAST>> Args)
  : Inner_Expr(std::move(Inner_Expr)), Callee(Callee), Args(std::move(Args)) {
}


NestedVariableExprAST::NestedVariableExprAST(std::unique_ptr<NameableExprAST> Inner_Expr, Parser_Struct *parser_struct, std::string type, Data_Tree data_type)
      : Inner_Expr(std::move(Inner_Expr)) {
  this->SetType(type);

  this->Name = this->Inner_Expr->Name;
  this->data_type = data_type;
}
 

Data_Tree UnkVarExprAST::GetLayoutDT(Data_Tree dt, ExprAST *init) {
    if (dt.Type!="layout")
        return dt;

    if (auto *stmt = dynamic_cast<NameableIdx*>(init)) {
        Data_Tree new_dt = Data_Tree("layout");
        new_dt.Nested_Data.push_back(dt.Nested_Data.front());
        dt.Nested_Data.erase(dt.Nested_Data.begin());
        for (int i=0; i<stmt->Idx->Idxs.size(); ++i)
            dt.Nested_Data.erase(dt.Nested_Data.begin());
        while(dt.Nested_Data.size()>0) {
            new_dt.Nested_Data.push_back(dt.Nested_Data.front());
            dt.Nested_Data.erase(dt.Nested_Data.begin());
        }
        return new_dt;
    }

    return dt;
}

void UnkVarExprAST::Checks() {
  for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
    const std::string &VarName = this->VarNames[i].first; 
    ExprAST *Init = this->VarNames[i].second.get();
    Data_Tree dt = Init->GetDataTree();

    if(Init->GetIsMsg()) {
      if(dt.Nested_Data.size()==0)
        LogBlue("Failed to receive message from " + Init->GetName() + ". Is it a channel?");
      dt = dt.Nested_Data[0];
    }

    dt = GetLayoutDT(dt, Init);
    data_typeVars[parser_struct->fn()][VarName] = dt;
  }



  for(auto &[name, expr] : this->VarNames) {
    expr->Checks();
    int owned_id = expr->GetIsOwned();
    if (owned_id != OM_non_obj)
        function_owns[parser_struct->fn()][name] = owned_id;
    int memid = expr->GetMemId()[0];
    if (memid != OM_non_obj) {
        fn_memid[parser_struct->base_name][name] = memid; 
        fn_memid_attr_to_branch[parser_struct->base_name][name][memid]\ 
                = ExprBranch(0,BranchId.cstmt,0,check_branch.memid);
          // std::cout << "attr " << name << " | " << memid << "\n";
        SetMemidDT(parser_struct->fn(),memid,  data_typeVars[parser_struct->fn()][name]);
    }
    Memids.push_back(memid);
  }
}

UnkVarExprAST::UnkVarExprAST(
  Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::string Type,
  std::vector<std::unique_ptr<ExprAST>> Notes)
  : VarExprAST(std::move(VarNames), std::move(Type)),
                Notes(std::move(Notes)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
}

bool UnkVarExprAST::GetNeedGCSafePoint() {
    return true;
}


TupleExprAST::TupleExprAST(
  Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::string Type,
  Data_Tree data_type) : VarExprAST(std::move(VarNames), std::move(Type)), data_type(data_type) {

  this->parser_struct = parser_struct;
  Line = parser_struct->line;

    
  for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
    const std::string &VarName = this->VarNames[i].first; 
    ExprAST *Init = this->VarNames[i].second.get();

    Data_Tree other_type = Init->GetDataTree();
    
    if(this->Type=="tuple")
      Check_Is_Compatible_Data_Type(data_type, other_type, parser_struct, Line);
    
    data_typeVars[parser_struct->fn()][VarName] = data_type;
  }
}

ListExprAST::ListExprAST(
  Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::string Type,
  Data_Tree data_type) : VarExprAST(std::move(VarNames), std::move(Type)), data_type(data_type) {

  this->parser_struct = parser_struct;
  Line = parser_struct->line;

  for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
    const std::string &VarName = this->VarNames[i].first; 
    ExprAST *Init = this->VarNames[i].second.get();

    Data_Tree other_type = Init->GetDataTree();
    
    Check_Is_Compatible_Data_Type(data_type, other_type, parser_struct, Line);
    
    data_typeVars[parser_struct->fn()][VarName] = data_type;
  }
}

DictExprAST::DictExprAST(
  Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::string Type,
  Data_Tree data_type) : VarExprAST(std::move(VarNames), std::move(Type)), data_type(data_type) {

    
  this->parser_struct = parser_struct;
  Line = parser_struct->line;

  for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
    const std::string &VarName = this->VarNames[i].first; 
    ExprAST *Init = this->VarNames[i].second.get();

    Data_Tree other_type = Init->GetDataTree();
    
    Check_Is_Compatible_Data_Type(data_type, other_type, parser_struct, Line);
    
    data_typeVars[parser_struct->fn()][VarName] = data_type;
  }
}


void DataExprAST::Checks() {
  // if(checked)
  //     return;
  // checked=true;
  for (unsigned i = 0, e = this->VarNames.size(); i != e; ++i) {
    if(this->isSelf)
      continue;    

    const std::string &VarName = this->VarNames[i].first;  
    ExprAST *Init = this->VarNames[i].second.get();

    Data_Tree init_dt = Init->GetDataTree();
    if (init_dt.Type=="layout")
        if (auto *stmt = dynamic_cast<NameableIdx*>(Init))
            init_dt = stmt->GetLayoutDT(init_dt);
    std::string init_type = init_dt.Type;

    Check_Is_Compatible_Data_Type(data_type, init_dt, parser_struct, Line);


    data_typeVars[parser_struct->fn()][VarName] = data_type;
    typeVars[parser_struct->fn()][IdentifierStr] = data_type.Type;



    create_fn = this->Type;
    create_fn = (create_fn=="tuple") ? "list" : create_fn;
    create_fn = create_fn + "_Create";

    DtHasCreateFn = (!data_type.is_array && (struct_create_fn.count(dt_type)>0 || TheModule->getFunction(create_fn)!=nullptr));

    if(DtHasCreateFn) {
      if (auto *null_stmt = dynamic_cast<NullPtrExprAST*>(this->VarNames[i].second.get())) {
            if (!(create_fn=="array_Create" || create_fn=="map_Create"))
              Semantic_Arguments_Check(parser_struct, Line, this->Notes, create_fn, true, this->Notes.size(), 1);
      }
    }
  }



  for(auto &[name, expr] : this->VarNames) {
    if (IsOwned&&dynamic_cast<NullPtrExprAST*>(expr.get())) {
        int owned_id = (*parser_struct->owned_id)++;
        function_owns[parser_struct->fn()][name]=owned_id;
        Ownedids.push_back(owned_id);
    } else {
        expr->Checks();
        int owned_id = (data_type.IsFromArena())
            ? expr->GetIsOwned() : OM_non_obj;
        Ownedids.push_back(owned_id);
        if (owned_id!=OM_non_obj)
            function_owns[parser_struct->fn()][name] = owned_id;
    }

  }

  SetMemId();
}
  
DataExprAST::DataExprAST(
  Parser_Struct *parser_struct,
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames,
  std::string Type, Data_Tree data_type, bool HasNotes, bool IsStruct,
  bool IsOwned,
  std::vector<std::unique_ptr<ExprAST>> Notes)
  : VarExprAST(std::move(VarNames), std::move(Type)), data_type(data_type), HasNotes(HasNotes), IsOwned(IsOwned), IsStruct(IsStruct),
                Notes(std::move(Notes)) {   
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  dt_type = "DT_"+data_type.Type;  
}

void DataExprAST::SetMemId() {
  if (has_memid)
      return;
  has_memid=true;

  for(auto &[name, expr] : this->VarNames) {
    int memid;
    if (IsOwned&&dynamic_cast<NullPtrExprAST*>(expr.get())) {
        memid = (data_type.IsFromArena())
                    ? (*parser_struct->mem_id)++
                    : OM_non_obj;
        if (!check_branch.IsNull())
            fn_conditional_created_memid[parser_struct->base_name].push_back(memid);
        fn_memid_to_expr[parser_struct->base_name][memid] = this;
        fn_memid[parser_struct->base_name][name] = memid;
        SetMemidDT(parser_struct->fn(),memid,data_type);
        Memids.push_back(memid);

        std::cout << "data: " << parser_struct->base_name << ": " <<  name << "|" << memid << "\n"; 
    } else {
        expr->Checks();
        memid = expr->GetMemId()[0];
        if (memid != OM_non_obj) {
            fn_memid[parser_struct->base_name][name] = memid;
            fn_memid_attr_to_branch[parser_struct->base_name][name][memid] \
                = ExprBranch(0,BranchId.cstmt,0,check_branch.memid);
          // std::cout << "attr " << name << " | " << memid << "\n";
            SetMemidDT(parser_struct->fn(),memid,data_type);
        }
    }
    Memids.push_back(memid);
    if (data_type.is_view)
        fn_views[parser_struct->base_name].push_back(memid);
  }
}






bool DataExprAST::GetNeedGCSafePoint() {
    return true;
}

MeminferExpr::MeminferExpr(Parser_Struct *parser_struct,
        std::vector<std::unique_ptr<ExprAST>> v)
    : v(std::move(v)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}
void MeminferExpr::Checks() {
    int rhs = newTy;
    int lhs = (v[0]->GetIsOwned()!=OM_non_obj) ? ownTy : memTy;

    if (v.size()==2)
        rhs = (v[1]->GetIsOwned()!=OM_non_obj) ? ownTy : memTy;

    memTy = std::max(lhs, rhs);

    std::cout << "memTy: " << memTy << ", lhs: " << lhs << ", rhs: " << rhs << "\n";
}


Data_Tree NewExprAST::GetDataTree(bool from_assignment) {
    if(data_type.Type!="")
        return data_type;

    // High-level class
    if (fn_ret_dt.count(Callee)==0) {
        Callee = DataName + "___init__";
        BaseCallee=Callee;
        if (Classes.count(DataName)==0)
            LogErrorS(Line, "New not implemented for data type " + DataName);
        is_high_level_obj = true;
        data_type = Data_Tree(DataName);
        data_type.is_own = MemoryType;
        FunctionChecks(Callee);
        return data_type;
    }

    // Other data types (DT_<data>)
    Data_Tree new_dt = fn_ret_dt[Callee];
    data_type = new_dt;
    data_type.is_own = MemoryType;
    return new_dt;
}

void NewExprAST::Checks() {
    if (checked)
        return;
    checked=true;
    Data_Tree dt = GetDataTree();
    if (meminfer_expr) {
        if (auto *meminfer_stmt = dynamic_cast<MeminferExpr*>(meminfer_expr.get())) {
            meminfer_expr->Checks();
            MemoryType = meminfer_stmt->memTy;
        }
    }

    if (MemoryType!=newTy&&OwnedId==OM_non_obj)
        OwnedId = (*parser_struct->owned_id)++;

    // if (MemId==OM_non_obj)
    MemId = (*parser_struct->mem_id)++;

    fn_memid_to_expr[parser_struct->base_name][MemId] = this;
    SetMemidDT(parser_struct->fn(),MemId,dt);
    if (!check_branch.IsNull())
        fn_conditional_created_memid[parser_struct->base_name].push_back(MemId);

    std::vector<Data_Tree> dts;
    for(auto &arg : this->Args)
        dts.push_back(arg->GetDataTree());
    CArgs = CallArgsTy(dts);

    Callee = SolveTemplate(parser_struct, Line, OwnedId!=OM_non_obj, Callee, CArgs);
}


NewExprAST::NewExprAST(Parser_Struct *parser_struct, std::string DataName, std::vector<std::unique_ptr<ExprAST>> Args, int memory_type, 
        std::unique_ptr<ExprAST> meminfer_expr)
            : DataName(DataName), MemoryType(memory_type),
              meminfer_expr(std::move(meminfer_expr)){
    this->Args = std::move(Args);
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
    Callee = DataName + "_Create";
    BaseCallee = DataName + "_Create";

    for(auto &arg : this->Args) {
        arg->Parent = this;
    }
}

bool NewExprAST::GetNeedGCSafePoint() {
    return true;
}

LibImportExprAST::LibImportExprAST(std::string LibName, bool IsDefault, Parser_Struct *parser_struct)
  : LibName(LibName), IsDefault(IsDefault) {

  this->parser_struct = parser_struct;
  Line = parser_struct->line;


  std::string ai_path = LibName+".nv";

  if (!(in_vec(LibName, imported_libs))) {
    
    bool has_nv=false, has_so_lib=false;
    std::string lib_path = std::getenv("NEVE_LIBS");

    std::string lib_dir = lib_path + "/" + LibName;
    std::string so_lib_path = lib_dir + "/lib.so";
    if (in_vec(so_lib_path, imported_libs))
        return;
    if(fs::exists(so_lib_path)) {
      has_so_lib=true;
      LibParser *lib_parser = new LibParser(lib_dir);
      
      lib_parser->ParseLibs();
      lib_parser->ImportLibs(so_lib_path, LibName, IsDefault);

      imported_libs.push_back(LibName);
    }




    std::string include_path = lib_dir + "/include.nv";
    if (in_vec(include_path, imported_libs))
        return;
    if(fs::exists(include_path)) {
      has_nv=true;
      get_tok_until_space();
      import_NEVE_File(include_path);
      imported_libs.push_back(include_path);
    } else 
      getNextToken(); // eat lib name
    



    if(!(has_nv||has_so_lib))
      LogErrorS(Line, "Failed to import library: " + LibName + ".\n\t    Could not find .nv or lib.so file.");
    else
      imported_libs.push_back(LibName);
  }
}

  
  
  
Data_Tree ReduceExprAST::GetDataTree(bool from_assignment) {
    bool is_reduce = functional_type == "reduce";
    auto dt = LHS->GetDataTree();

    std::string type = dt.Type;
    if (dt.Type=="layout") {
        std::string inner = dt.Nested_Data[0].Type;
        fn = inner + "_buffer";
        if(is_reduce)
            return Data_Tree(inner);
        else
            return dt;

    }
    if (dt.is_array||dt.is_buffer) {
        fn = type + "_buffer";
        if(is_reduce)
            return Data_Tree(type);
        else
            return dt;
    }
    if (type=="array") {
        std::string inner = dt.Nested_Data[0].Type;
        fn = "array_"+inner;
        if(is_reduce)
            return dt.Nested_Data[0];
        else
            return dt;
    }
    if (type=="map") {
        std::string inner = dt.Nested_Data[1].Type;
        fn = "map_"+inner;
        if(is_reduce)
            return dt.Nested_Data[1];
        else
            return dt;
    }
    return dt;
}
  

void ReduceExprAST::Checks() {
    GetDataTree();

    std::string gpu_str = (parser_struct->gpu>0)  ? "gpu_" : "";
    std::string callee = fn + "_" + gpu_str + functional_type + "_" + op_map[Op];
    FunctionChecks(callee);
}
  
ReduceExprAST::ReduceExprAST(Parser_Struct *parser_struct, std::unique_ptr<ExprAST> LHS,
                             char Op, std::string functional_type)
            : LHS(std::move(LHS)),
              Op(Op), functional_type(functional_type) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}
  
  
  
LambdaExprAST::LambdaExprAST(Parser_Struct *parser_struct, std::string lambda_fn, std::vector<std::string> Args)
    : lambda_fn(lambda_fn), Args(std::move(Args)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}

  
  
Data_Tree MapitExprAST::GetDataTree(bool from_assignment) {
    Checks();
    return LHS->GetDataTree();
}


void MapitExprAST::Checks() {
    if (Check)
        return;
    Check=true;


    Data_Tree dt = this->LHS->GetDataTree();
    std::string scope = this->Lambda->lambda_fn;

    

    int first_idx;
    if (parser_struct->gpu>0)
        first_idx = 0;
    else {
        first_idx = 1;
        this->Lambda->ArgsType.push_back(Data_Tree("any"));
    }

    if (dt.is_buffer||dt.is_array) {
        fn = dt.Type + "_buffer";
        this->Lambda->ArgsType.push_back(Data_Tree(dt.Type));
        data_typeVars[scope][this->Lambda->Args[first_idx]] = Data_Tree(dt.Type);
    }
    if (dt.Type=="array") {
        fn = "array_" + dt.Nested_Data[0].Type;
        this->Lambda->ArgsType.push_back(dt.Nested_Data[0]);
        data_typeVars[scope][this->Lambda->Args[first_idx]] = dt.Nested_Data[0];
    }
    if (dt.Type=="map") {
        fn = "map_" + dt.Nested_Data[1].Type;
        this->Lambda->ArgsType.push_back(dt.Nested_Data[1]);
        data_typeVars[scope][this->Lambda->Args[first_idx]] = dt.Nested_Data[1];
    }
    
    std::string gpu_str = (parser_struct->gpu>0) ? "_gpu" : "";
    fn+=gpu_str+"_mapit";
}

MapitExprAST::MapitExprAST(Parser_Struct *parser_struct, std::unique_ptr<ExprAST> LHS, std::unique_ptr<LambdaExprAST> Lambda)
    : LHS(std::move(LHS)), Lambda(std::move(Lambda)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

}
  

Data_Tree LayoutExprAST::GetDataTree(bool) {
    dt = Data_Tree("layout");
    dt.Nested_Data.push_back(Data_Tree(data_type_to_name()[type]));
    for (int i=0; i<CArgs.size(); ++i) {
        auto &expr = CArgs[i]->expr;
        std::string name = (expr) ? CArgs[i]->expr->Name : CArgs[i]->name;
        dt.Nested_Data.push_back(Data_Tree(name));
    }
    if (smem)
        dt.Nested_Data.push_back(Data_Tree("smem"));

    dt.is_smem = smem;
    return dt;
}




LayoutExprAST::LayoutExprAST(Parser_Struct *parser_struct, uint16_t type,
        std::vector<std::unique_ptr<CompiledArgs>> CArgs, std::vector<std::unique_ptr<ExprAST>> Args, bool smem) 
    : type(type), CArgs(std::move(CArgs)),
      Args(std::move(Args)), smem(smem) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
    GetDataTree();
}


FnCompiledValues HandleCompiledArgs(Parser_Struct *parser_struct,
        std::string fn_name, CallArgsTy CompiledArgsVec) {

    FnCompiledValues fn_compiled_values; 
    if (Fn_Compiled_Args.count(fn_name)==0) {
        fn_compiled_values.has=false;
        return fn_compiled_values;
    }

    auto compiled_args = &Fn_Compiled_Args[fn_name];
    
    int last_int=0, last_float=0, last_string=0;
    
    for (auto &arg : *compiled_args) {
        std::string type = arg->dt.Type;
        std::string name = arg->name;
        if (type=="int")
            fn_compiled_values.AddInt(name, CompiledArgsVec.ints[last_int++]);
        else
            std::cout << "unimplemented comptime pass " << type << "\n";
    }

    return fn_compiled_values;
}

void LaunchExprAST::Checks() {
    // std::cout << "CHECK LAUNCH:  " << parser_struct->fn() << "|" << fn_name << "\n";
    Semantic_Arguments_Check(parser_struct, Line, Args, fn_name, false, Args.size(), 0);
}

LaunchExprAST::LaunchExprAST(Parser_Struct *parser_struct, std::unique_ptr<ExprAST> Grid,
        std::unique_ptr<ExprAST> Block,
        std::unique_ptr<ExprAST> Smem,
        std::unique_ptr<ExprAST> Stream,
        std::vector<std::unique_ptr<ExprAST>> Args,
        CallArgsTy CompiledArgsVec,
        std::string fn_name) 
    : Grid(std::move(Grid)), Block(std::move(Block)), Args(std::move(Args)),
      Smem(std::move(Smem)), Stream(std::move(Stream)),
      CompiledArgsVec(CompiledArgsVec),
      fn_name(fn_name) {
    this->parser_struct = parser_struct;

    this->Grid->Parent=this;
    this->Block->Parent=this;

    if (auto stmt = dynamic_cast<NewVecExprAST*>(this->Grid.get())) {
        for (int i=stmt->Values.size(); i<3; i++)
            stmt->Values.insert(stmt->Values.end(), std::make_unique<IntExprAST>(1));
    }

    if (auto stmt = dynamic_cast<NewVecExprAST*>(this->Block.get())) {
        for (int i=stmt->Values.size(); i<3; i++)
            stmt->Values.insert(stmt->Values.end(), std::make_unique<IntExprAST>(1));
    }

    
    CompiledArgs = HandleCompiledArgs(parser_struct, fn_name, CompiledArgsVec);

    
    if (CompiledArgs.has)
        fn_name = mangle_cargs_proto(fn_name);
}
  
  
Data_Tree UnaryExprAST::GetDataTree(bool from_assignment) {
    if (Opcode=='!')
        return Data_Tree("bool");
    return Operand->GetDataTree();
}

void UnaryExprAST::Checks() {
    auto op_dt = Operand->GetDataTree();
    std::string opposite_fn = op_dt.Type + "_opposite";

    if (fn_ret_dt.count(opposite_fn)) {
        FunctionChecks(opposite_fn);
        IsOppositeFn=true;
    }
}

  /// UnaryExprAST - Expression class for a unary operator.
UnaryExprAST::UnaryExprAST(int Opcode, std::unique_ptr<ExprAST> Operand, Parser_Struct *parser_struct)
    : Opcode(Opcode), Operand(std::move(Operand)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->Operand->Parent = this;
}
  
bool UnaryExprAST::GetNeedGCSafePoint() {
    return Operand->GetNeedGCSafePoint();
}
  

inline void correspondTemplateType(Data_Tree &arg_dt, Data_Tree &sent_dt,
        std::string &key,
        std::map<std::string, std::string> &ret_map, bool &found) {
    if (arg_dt.Type==key) {
        found=true;
        ret_map[key] = sent_dt.Type;
        return;
    }
    for (int i=0; i<arg_dt.Nested_Data.size();++i) {
        correspondTemplateType(arg_dt.Nested_Data[i], sent_dt.Nested_Data[i],
                key, ret_map, found);
        if (found)
            return;
    }
}

inline void buildTemplateOpCorrespondence(Parser_Struct *parser_struct,
        std::string op, Data_Tree &dt, Data_Tree &L_dt, Data_Tree &R_dt,
        std::map<std::string, std::string> &ret_map) {

    std::string type = dt.Type;
    if (!in_vec(type,data_tokens)&&!in_vec(type,compound_tokens)&&type!="layout") {
        auto proto = FunctionProtos[op].get();
        bool found=false;
        correspondTemplateType(proto->Types[0], L_dt, type, ret_map, found);
        if (!found)
            correspondTemplateType(proto->Types[1], R_dt, type, ret_map, found);
    }

    for (int i=0; i<dt.Nested_Data.size(); ++i) {
        buildTemplateOpCorrespondence(parser_struct, op, dt.Nested_Data[i], L_dt, R_dt, ret_map);
    }
}

void GetSubmitedCValues_Recursive(FnCompiledValues &cvalues,
                    Parser_Struct *parser_struct, Data_Tree dt) {
    if (parser_struct->cvalues.dts.count(dt.Type)>0) {
        std::string type = parser_struct->cvalues.dts[dt.Type].Type;
        if (type=="int")
            cvalues.AddInt(dt.Type, parser_struct->cvalues.ints[dt.Type]);
    }
    for (auto &inner_dt : dt.Nested_Data)
        GetSubmitedCValues_Recursive(cvalues, parser_struct, inner_dt);
}

FnCompiledValues BinaryExprAST::GetSubmitedCValues() {
    FnCompiledValues cvalues;
    GetSubmitedCValues_Recursive(cvalues, parser_struct, L_dt);
    GetSubmitedCValues_Recursive(cvalues, parser_struct, R_dt);
    return cvalues;
}

FnCompiledValues NameableCall::GetSubmitedCValues() {
    FnCompiledValues cvalues;
    for(auto &type : Types) 
        GetSubmitedCValues_Recursive(cvalues, parser_struct, type);
    return cvalues;
}


void BinaryExprAST::SetCasts(bool from_assignment) {

  Elements = LType + "_" + RType;    

  // casts
  if (Elements=="int_float") {
    Elements = "float_float"; 
    cast_L_to="int_to_float";
  }
  if (Elements=="bf16_float") {
    if (Op=='=') {
        Elements = "bf16_bf16"; 
        cast_R_to="float_to_bf16";
    } else {
        Elements = "float_float"; 
        cast_L_to="bf16_to_float";
    }
  }
  if (Elements=="float_int") {
    Elements = "float_float"; 
  }

  if (Elements=="bf16_int") {
    Elements = "bf16_bf16"; 
    cast_R_to = "int_to_bf16";
  }

  if (LType!=RType&&in_vec(LType, int_types)&&in_vec(RType, int_types)) {
    //Cast to L int type
    Elements = LType+"_"+LType;
    cast_R_to = "to_"+LType;
  }
  if (Elements=="float_bf16") {
    Elements = "float_float"; 
    cast_R_to="bf16_to_float";
  }
  if (Elements=="float_bool") {
    Elements = "float_float"; 
    cast_R_to="bool_to_float";
  }
  if (Elements=="int_bool") {
    Elements = "int_int"; 
    cast_R_to="bool_to_int";
  }

  if (in_vec(LType, {"str", "charv"})) {
      if (RType!="int"&&in_vec(RType, int_types)) {
          cast_R_to="to_int";
          Elements = LType+"_int";
      }
  }


  if (Op=='=') {
    std::string Lnested = (L_dt.Nested_Data.size()>0)
        ? L_dt.Nested_Data[0].Type : LType;
    std::string Rnested = (R_dt.Nested_Data.size()>0)
        ? R_dt.Nested_Data[0].Type : RType;
    std::string elements = Lnested+"_"+Rnested;

      if (elements=="bf16_float") {
        cast_R_to="float_to_bf16";
      }
  }
}


Data_Tree BinaryExprAST::GetDataTree(bool from_assignment) {
  std::string operation = op_map[Op];
  L_dt = LHS->GetDataTree(Op=='=');
  R_dt = RHS->GetDataTree();


  LType = UnmangleVec(L_dt), RType = UnmangleVec(R_dt);
  if(ends_with(LType, "channel"))
    LType = "channel";
  if(ends_with(RType, "channel"))
    RType = "channel";

  if ((LType=="list"||RType=="list") && Op!='=')
    LogErrorS(Line, "Tuple elements type are unknown during parsing type. Please load the element into a static type variable first.");


  
  if (LType=="layout") {
      if (auto *stmt = dynamic_cast<NameableIdx*>(LHS.get())) {
        L_dt = stmt->GetLayoutDT(L_dt, Op=='=');
        LType = UnmangleVec(L_dt);
      }
  }
  if (RType=="layout") {
      if (auto *stmt = dynamic_cast<NameableIdx*>(RHS.get())) {
        R_dt = stmt->GetLayoutDT(R_dt, Op=='=');
        RType = UnmangleVec(R_dt);
      }
  }

  if (LType=="char"&&Op==tok_offby) {
    Data_Tree ret_dt = Data_Tree("char");
    ret_dt.is_buffer=true;
    Elements = "buffer_i8_" + RType;    
    Operation = Elements + "_" + operation;
    return ret_dt;
  }



  if (LType=="char")
      LType = "i8";
  if (RType=="char")
      RType = "i8";


  Elements = LType + "_" + RType;    
  if (Elements=="float_int"&&Op!=tok_offby)
    cast_R_to="int_to_float";


  if(auto *LHSV = dynamic_cast<NameableIdx *>(this->LHS.get())) {}
  else {
      if (L_dt.is_buffer)
        LType = "buffer_"+LType;
  }
  if(auto *RHSV = dynamic_cast<NameableIdx *>(this->RHS.get())) {}
  else {
      if (R_dt.is_buffer)
        RType = "buffer_"+RType;
  }




  if (L_dt.is_array)
    LType = "buffer_"+LType;
  if (R_dt.is_array)
    RType = "buffer_"+RType;

  bool has_generic = (L_dt.Type=="layout"||R_dt.Type=="layout");

  SetCasts(from_assignment);


  if (Operation==""||!IsSpecialization)
      Operation = Elements + "_" + operation;


  if (LType=="channel"
          &&!in_str(RType, primary_data_tokens)&&RType!="str")
    Operation = "channel_void_message";



  BaseOperation = Operation;
  FunctionChecks(Operation);

  if (RType=="channel" && !in_str(LType, primary_data_tokens)&&LType!="str") {
    Operation = "void_channel_message";
    BaseOperation = Operation;
  }
  std::string type;
  if (Operation=="int_int_div")
    type = "float";
  else if (LType=="layout"&&Op==tok_offby) {
    Data_Tree ret_dt = Data_Tree(L_dt.Nested_Data[0]);
    ret_dt.is_buffer=true;
    return ret_dt;
  }
  else if (Elements=="vec_vec")
      return L_dt;
  else if (Elements=="vec_int")
      return L_dt;
  else if (Elements=="int_vec")
      return R_dt;
  else if (ops_type_return.count(Operation)>0)
    return Data_Tree(ops_type_return[Operation]);
  else if (fn_ret_dt.count(Operation)&&!has_generic) {
    IsCall=true;
    fn_deps[parser_struct->fn()].push_back(Operation);
    Data_Tree dt = fn_ret_dt[Operation];
    return dt;
  }
  else if (elements_type_return.count(Elements)>0) 
    type = elements_type_return[Elements];
  else if (is_store_sugar) {
      if (LType=="layout") {
          std::vector<Data_Tree> Types = {L_dt, R_dt};
          std::string fn = (has_generic) ? Operation : operation; 
            bool found;

            CallArgsTy CArgs = CallArgsTy(Types);
            CArgs.cvalues = GetSubmitedCValues();
            CArgs.args = {LHS->GetName(), RHS->GetName()};
            Operation = GetFnVersion(parser_struct, Operation, CArgs, found, true, true);

            if (!found) {
                Operation = GenTemplate(parser_struct, fn, CArgs,
                        found, !has_generic);
            }

            DynamicArgs = std::move(GetDynamicArgs(parser_struct,
                            Line, fn,
                            CArgs, found));
            // GetLayoutTiles(fn, L_dt, R_dt, CArgs, DynamicArgs);


            FunctionChecks(Operation);

      }

      if (auto *rstmt = dynamic_cast<BinaryExprAST*>(RHS.get()))
          rstmt->is_fused = (rstmt->Op=='@');
      return L_dt;
  }
  else {
      if (Op!='=') {
          std::string fn = (has_generic) ? Operation : operation; 

          std::cout << "GENERIC OP " << fn << " () " << has_generic << "\n";
          std::cout << " " << (Template_FnAST.count(fn)>0) << "\n";

          if (Template_FnAST.count(fn)>0) {
            bool found;
            is_fused = (Parent!=nullptr&&Op=='@');

            std::vector<Data_Tree> Types = {L_dt, R_dt};
            if (is_fused) {
                if (auto *parent_stmt = dynamic_cast<BinaryExprAST*>(Parent)) {
                    Data_Tree parent_dt = parent_stmt->LHS->GetDataTree();
                    Types.push_back(parent_dt);
                }
            }
            std::cout << "FUSED " << is_fused << "\n";
            L_dt.Print();
            R_dt.Print();

            CallArgsTy CArgs = CallArgsTy(Types);
            CArgs.cvalues = GetSubmitedCValues();
            CArgs.args = {LHS->GetName(), RHS->GetName()};
            Operation = GetFnVersion(parser_struct, Operation, CArgs, found, true, true);

            if (!found) {
                Operation = GenTemplate(parser_struct, fn, CArgs,
                        found, !has_generic);
            }

            DynamicArgs = std::move(GetDynamicArgs(parser_struct,
                                        Line, 
                                        fn, CArgs, found));
            // GetLayoutTiles(fn, L_dt, R_dt, CArgs, DynamicArgs);

            FunctionChecks(Operation);



            if (found) {
                IsCall=true;
                fn_deps[parser_struct->fn()].push_back(Operation);

                return fn_ret_dt[Operation];
            }
          }

          std::cout << "Elements " << Elements << "\n";
          std::cout << "elements_type_return " << elements_type_return.count(Elements) << "\n";


          std::cout << "Ldt " << LType << ", " << LHS->GetName() << "\n";
          std::cout << "Rdt " << RType << "\n";
          LogErrorS(Line, "("+parser_struct->fn()+") Operation function " + Operation + " not found.");
      }
  }

  return Data_Tree(type);
}

bool IsPositionalArg(Parser_Struct *parser_struct, std::string name) {
    if (ArgsInit.count(parser_struct->parse_fn)>0) {
        if (ArgsInit[parser_struct->parse_fn].count(name)> 0)
            return true;
    }
    return false;
}



inline bool AreMemidsSeparatedByIfExpr(std::string fn,
        std::string name, int cur_memid, int prev_memid) {
    uint16_t prev_scope = fn_memid_attr_to_branch[fn][name][prev_memid].cstmt;
    uint16_t cur_scope = fn_memid_attr_to_branch[fn][name][cur_memid].cstmt;
    

    if (prev_scope!=cur_scope)
        return match_cstmt_has_if(fn, cur_scope, prev_scope);

    uint16_t prev_branch = fn_memid_attr_to_branch[fn][name][prev_memid].memid;
    uint16_t cur_branch = fn_memid_attr_to_branch[fn][name][cur_memid].memid;

    return prev_branch!=cur_branch;
}

inline bool SameBranch(std::string fn,
        std::string name, int cur_memid, int prev_memid) {
    uint16_t prev_scope = fn_memid_attr_to_branch[fn][name][prev_memid].cstmt;
    uint16_t cur_scope = fn_memid_attr_to_branch[fn][name][cur_memid].cstmt;

    // If it is an if, match whether both belong to the same then or the else branch
    // Branch defaults to zero
    uint16_t prev_branch = fn_memid_attr_to_branch[fn][name][prev_memid].memid;
    uint16_t cur_branch = fn_memid_attr_to_branch[fn][name][cur_memid].memid;

    return prev_scope==cur_scope&&prev_branch==cur_branch;
}

void AliasMemid(std::string fn, std::string name, int memid, bool &checked) {
    if (checked)
        return;
    checked=true;

    std::vector<int> aliases;
    if (fn_memid[fn].count(name)!=0&&!check_branch.IsNull()) {
        int prev_id = fn_memid[fn][name];
        if (prev_id==memid)
            return;

        // std::cout << "Check  " << fn << " -> " << memid << "|" << prev_id << ": " << sep << "\n";
        if (AreMemidsSeparatedByIfExpr(fn, name, memid, prev_id))
            aliases.push_back(prev_id);

        for(auto &prev_alias_group : fn_memid_alias[fn][prev_id]) {
            for(auto &prev_alias : prev_alias_group) {
                if (AreMemidsSeparatedByIfExpr(fn, name, memid, prev_alias)
                    &&(prev_alias!=memid)
                    ) {
                // std::cout << "check  " << fn << " -> " << memid << "|" << prev_alias << ": " << sep << "\n";
                    aliases.push_back(prev_alias);
                }
            }
        }
        // Substitution
        if (SameBranch(fn, name, memid, prev_id))
            fn_memid_alias[fn][prev_id].pop_back();
    }

    if (aliases.size()>0)
        fn_memid_alias[fn][memid].push_back(aliases);
}


void BinaryExprAST::Checks() {
  LHS->Checks();
  RHS->Checks();
  Data_Tree dt = GetDataTree();

  if (auto *nameable = dynamic_cast<Nameable*>(LHS.get()))
    nameable->IsAttr=Op=='='||is_store_sugar;



  int memid = RHS->GetMemId()[0];

  if (IsCall&&Memids.size()==0) {
      memid = (*parser_struct->mem_id)++;
      Memids.push_back(memid);
      SetMemidDT(parser_struct->fn(),memid,dt);
      fn_memid_to_expr[parser_struct->base_name][memid] = this;
      if (!check_branch.IsNull())
          fn_conditional_created_memid[parser_struct->base_name].push_back(memid);
      if (fn_with_owned_ret.count(BaseOperation)>0) {
          OwnedId = (*parser_struct->owned_id)++;
      }
      CArgs = CallArgsTy({L_dt, R_dt});
      CArgs.template_ret = fn_ret_dt[Operation];
  }

  if (Op=='='&& memid!=OM_non_obj) {
    if (auto *nameable = dynamic_cast<Nameable*>(LHS.get())) {
        if (nameable->Depth==1) {
          std::string name = nameable->GetName(); 
          int owned_id = RHS->GetIsOwned();
          function_owns[parser_struct->fn()][name] = owned_id;

          // std::cout << "attr branch " << name << " | " << memid << ": "  << BranchId.cstmt<< "\n";
          fn_memid_attr_to_branch[parser_struct->base_name][name][memid]\
                = ExprBranch(0,BranchId.cstmt,0,check_branch.memid);
          // std::cout << "--------- " << Line <<". "<< name << " = " << RHS->GetName() << "\n";
          
          AliasMemid(parser_struct->base_name, name, memid, checked_alias);
          fn_memid[parser_struct->base_name][name] = memid;
          SetMemidDT(parser_struct->fn(),memid,R_dt);

          data_typeVars[parser_struct->fn()][name].is_own = R_dt.is_own;
          data_typeVars[parser_struct->fn()][name].is_view = R_dt.is_view;
        }
    }
  }

  std::string LType = L_dt.Type;
  std::string Lname = LHS->GetName();

  if (IsPositionalArg(parser_struct, Lname))
    return;
  

  std::string RType = R_dt.Type;
  // std::cout << LType << "|" << RType << " -- " << Op << "\n";


  // --- Handle store --- //
  if (Op == '=' || (Op==tok_arrow&&!begins_with(Elements, "channel"))) {


    // ch <-
    if(Op==tok_arrow) {
      if(ChannelDirections[parser_struct->fn()].count(this->RHS->GetName())==0)
        LogErrorS(Line, "Could not find channel " + this->RHS->GetName());
      if(ChannelDirections[parser_struct->fn()][this->RHS->GetName()]==ch_receiver)
        LogErrorS(Line, "Trying to unpack data from a receiver only channel.");
      
    }
    if (this->LHS->GetIsList()) {
        Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);
        return;
    }

    else if(auto *LHSV = dynamic_cast<NameableIdx *>(this->LHS.get())) {

        Data_Tree dt = LHSV->GetDataTree(true);
        LType = dt.Type;

        // map["x"] = y
        if(LType=="map") {
            Data_Tree map_dt = dt;
            Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);
            std::string key_type = map_dt.Nested_Data[0].Type;
            std::string query_type = LHSV->Idx->GetDataTree().Type;


            if (!(query_type=="int"&&key_type=="float")&&\
                  query_type!=key_type)
                    LogErrorS(Line, "Querying " + key_type + " map with " + LHSV->Idx->GetDataTree().Type);
        }

        // arr[x] = y
        if (LType=="array")
          Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);
    }

    // is_alloca
    else if(!this->LHS->GetSelf()&&!this->LHS->GetIsAttribute()) {
      Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);

      if (data_typeVars[parser_struct->fn()].count(Lname)==0)
          LogErrorS(Line, "Variable " + Lname + " not yet declared");
      
    } else
        Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);

    return;
  }


  // --- Handle operation --- //
  
  CheckIsSenderChannel(Elements, parser_struct, Line, Lname);

  if(L_dt.Type=="channel"||R_dt.Type=="channel")
    Check_Is_Compatible_Data_Type(L_dt, R_dt, parser_struct, Line);
}


BinaryExprAST::BinaryExprAST(char Op, std::unique_ptr<ExprAST> LHS,
              std::unique_ptr<ExprAST> RHS, Parser_Struct *parser_struct)
    : Op(Op), LHS(std::move(LHS)), RHS(std::move(RHS)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;

  this->LHS->Parent = this;
  this->RHS->Parent = this;
}
  
  
  





  
  
  
  
  
 
  




void RetExprAST::Checks() {
    std::string fn = parser_struct->fn();
    return_expected_type = fn_ret_dt[fn];

    if (this->Vars.size()==1) {
        returning_type = this->Vars[0]->GetDataTree();

        if (!Check_Is_Compatible_Data_Type(return_expected_type, returning_type, parser_struct, Line))
            std::cout << "*Incompatible return type" << ".\n\n\n";
    }

    for(auto &var : this->Vars) {
        var->Checks();
        int ownid = var->GetIsOwned();
        if (ownid!=OM_non_obj) {
            fn_with_owned_ret[fn]=1;
            break;
        }
    }
}


RetExprAST::RetExprAST(std::vector<std::unique_ptr<ExprAST>> Vars,
                       Parser_Struct *parser_struct)
    : Vars(std::move(Vars)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

    for(auto &var : this->Vars)
        var->Parent = this;
}
    
  
fn_descriptor::fn_descriptor(const std::string &Name, const std::string &Return) : Name(Name), Return(Return) {}

ClassExprAST::ClassExprAST(Parser_Struct *parser_struct, const std::string &Name, const std::vector<fn_descriptor> &Functions)
  : Name(Name), Functions(Functions) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

    for(auto &[attr,dt] : data_typeVars[Name]) {
        if (!in_vec(attr,ctor_init_vars[Name])&&Classes.count(dt.Type)!=0)
            ctor_unnitialized[Name].push_back(attr);
    }
}


// nlohmann::json ClassExprAST::toJSON() {
//   std::cout << "class to json" << ".\n";
//   nlohmann::json j;
//   j["type"] = "class";
//   j["name"] = Name;

//   j["fields"] = nlohmann::json::array();
//   for (const auto &pair : typeVars[Name]) {
//     nlohmann::json type_j;
//     type_j["name"] = pair.first;
//     type_j["type"] = pair.second;
//     j["fields"].push_back(type_j);
//   }


//   j["fields"] = nlohmann::json::array();
//   for (const auto &pair : typeVars[Name]) {
//     nlohmann::json type_j;
//     type_j["name"] = pair.first;
//     type_j["type"] = pair.second;
//     j["fields"].push_back(type_j);
//   }

//   j["methods"] = nlohmann::json::array();
//   for (const auto &fn : Functions) {
//     nlohmann::json method_j;
//     method_j["args"] = nlohmann::json::array();
//     for (int i=0; i<fn.ArgNames.size(); ++i) {
//       nlohmann::json arg_j;
//       arg_j["name"] = fn.ArgNames[i];
//       arg_j["type"] = fn.ArgTypes[i];
//       method_j["args"].push_back(arg_j);
//     }
//     method_j["name"] = fn.Name;
//     method_j["return"] = fn.Return;
//     j["methods"].push_back(method_j);
//   }

//   return j;
// }
  
GCSafePointExprAST::GCSafePointExprAST(Parser_Struct *parser_struct) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
}
  
void ForExprAST::Checks() {
    typeVars[parser_struct->fn()][VarName] = Start->GetDataTree().Type;
    data_typeVars[parser_struct->fn()][VarName] = Start->GetDataTree();
    for (auto &body : Body) {
        body->Checks();
    }
}

void ForInExprAST::Checks() {

  data_type = Vec->GetDataTree();
  if(data_type.Nested_Data.size()==0) {
    LogError(Line, "Using a non-compound data type at a \"for in\" expression.");
    data_type.Print();
  }
  data_typeVars[parser_struct->fn()][VarName] = data_type.Nested_Data[0];
  Type = data_type.Nested_Data[0].Type;
  for (auto &body : Body) {
      body->Checks();
  }
}


void ForEachExprAST::Checks() {
  data_typeVars[parser_struct->fn()][VarName] = Type;
  data_typeVars[parser_struct->fn()]["attr_name"] = Data_Tree("str");
  for (auto &body : Body) {
      body->Checks();
  }
}

void IfExprAST::Checks() {
    auto prev_check_branch = check_branch;
    check_branch = ExprBranch(0,BranchId.cstmt,0,1);
    base_memid = *(parser_struct->mem_id);
    pre_memid = fn_memid[parser_struct->base_name];
    for (auto &body : Then)
        body->Checks();
    then_memid = fn_memid[parser_struct->base_name];
    check_branch = ExprBranch(0,BranchId.cstmt,0,2);
    for (auto &body : Else)
        body->Checks();
    check_branch = prev_check_branch;
    else_memid = fn_memid[parser_struct->base_name];
}  




/// IfExprAST - Expression class for if/then/else.
IfExprAST::IfExprAST(Parser_Struct *parser_struct,
          std::unique_ptr<ExprAST> Cond,
          std::vector<std::unique_ptr<ExprAST>> Then,
          std::vector<std::unique_ptr<ExprAST>> Else,
          uint64_t scope_depth, uint64_t control_stmt_id, uint64_t branch_id)
    : Cond(std::move(Cond)), Then(std::move(Then)), Else(std::move(Else)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;

  uint64_t depth = scope_depth+1;
  BranchId = ExprBranch(depth&MASK_16, control_stmt_id, 2, branch_id);

  fn_conditional_stmt[parser_struct->fn()][control_stmt_id] = this;



  for (auto &body : this->Then) {
      if (body->BranchId.IsCstmtSkip())
          continue;
      // no skip, may overwrite the if branch if not found
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }
  for (auto &body : this->Else) {
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }


  SetCstmtParent(parser_struct, this->Then, control_stmt_id);
  SetCstmtParent(parser_struct, this->Else, control_stmt_id);
}
  
  
/// ForExprAST - Expression class for for.
ForExprAST::ForExprAST(const std::string &VarName, std::unique_ptr<ExprAST> Start,
          std::unique_ptr<ExprAST> End, std::unique_ptr<ExprAST> Step,
          std::vector<std::unique_ptr<ExprAST>> Body,
          Parser_Struct *parser_struct,
          uint64_t scope_depth, uint64_t control_stmt_id)
    : VarName(VarName), Start(std::move(Start)), End(std::move(End)),
      Step(std::move(Step)), LoopInterface(std::move(Body)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

  uint64_t depth = scope_depth+1;
  uint64_t branch_id = (depth<<48) | (control_stmt_id << 32) | (1<<16) | (uint64_t)2;

  BranchId = ExprBranch(depth, control_stmt_id, 1, 2);

  fn_conditional_stmt[parser_struct->fn()][control_stmt_id] = this;
  fn_loop_stmt[parser_struct->fn()][control_stmt_id] = this;

  for (auto &body : this->Body) {
      if (body->BranchId.IsCstmtSkip())
          continue;
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }

  SetCstmtParent(parser_struct, this->Body, control_stmt_id);
}

  

/// ForExprAST - Expression class for for.
ForInExprAST::ForInExprAST(const std::string &VarName,
          std::unique_ptr<ExprAST> Vec,
          std::vector<std::unique_ptr<ExprAST>> Body, 
          Parser_Struct *parser_struct,
          uint64_t scope_depth, uint64_t control_stmt_id)
    : VarName(VarName), Vec(std::move(Vec)),
      LoopInterface(std::move(Body)) {

  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->data_type = data_type;
  typeVars[parser_struct->fn()][VarName] = "foreach_control_var";

  this->Vec->Parent = this;
  uint64_t depth = scope_depth+1;
  BranchId = ExprBranch(depth, control_stmt_id, 1, 2);

  fn_conditional_stmt[parser_struct->fn()][control_stmt_id] = this;
  fn_loop_stmt[parser_struct->fn()][control_stmt_id] = this;


  for (auto &body : this->Body) {
      if (body->BranchId.IsCstmtSkip())
          continue;
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }

  SetCstmtParent(parser_struct, this->Body, control_stmt_id);
}


ForEachExprAST::ForEachExprAST(const std::string &Type,
          const std::string &VarName,
          std::unique_ptr<ExprAST> Obj,
          std::vector<std::unique_ptr<ExprAST>> Body, 
          Parser_Struct *parser_struct,
          uint64_t scope_depth, uint64_t control_stmt_id)
    : VarName(VarName), Type(Type), Obj(std::move(Obj)), Body(std::move(Body)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->data_type = data_type;

  this->Obj->Parent = this;
  uint64_t depth = scope_depth+1;
  BranchId = ExprBranch(depth, control_stmt_id, 1, 2);

  fn_conditional_stmt[parser_struct->fn()][control_stmt_id] = this;
  fn_loop_stmt[parser_struct->fn()][control_stmt_id] = this;


  for (auto &body : this->Body) {
      if (body->BranchId.IsCstmtSkip())
          continue;
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }

  SetCstmtParent(parser_struct, this->Body, control_stmt_id);
}

void MainExprAST::Checks() {
  for (auto &body : Bodies)
      body->Checks();
}
void WhileExprAST::Checks() {
  for (auto &body : Body) {
    if (body->parser_struct->fn()!=parser_struct->fn())  {
        std::cout << "CHANGE  " <<body->parser_struct->fn() << " to " << parser_struct->fn() << "\n"; 
    }
    body->Checks();
  }
}

  /// WhileExprAST - Expression class for while.
WhileExprAST::WhileExprAST(std::unique_ptr<ExprAST> Cond, std::vector<std::unique_ptr<ExprAST>> Body, Parser_Struct *parser_struct,
        uint64_t scope_depth, uint64_t control_stmt_id)
  : Cond(std::move(Cond)), LoopInterface(std::move(Body)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

  uint64_t depth = scope_depth+1;
  BranchId = ExprBranch(depth, control_stmt_id, 1, 2);

  fn_conditional_stmt[parser_struct->fn()][control_stmt_id] = this;
  fn_loop_stmt[parser_struct->fn()][control_stmt_id] = this;

  for (auto &body : this->Body) {
      if (body->BranchId.IsCstmtSkip())
          continue;
      body->Traverse([this](ExprAST *node) {
        ExprSetBranch(node, BranchId);
      });
  }
  SetCstmtParent(parser_struct, this->Body, control_stmt_id);
}

BreakExprAST::BreakExprAST() {}
ContinueExprAST::ContinueExprAST() {}

IndexExprAST::IndexExprAST(std::vector<DimSlice> Idxs)
            : Idxs(std::move(Idxs)) {
  Size = this->Idxs.size();
}
void IndexExprAST::Checks() {
    for(auto &dim_slice : Idxs) {
        if (dim_slice.start)
            dim_slice.start->Checks();
        if (dim_slice.end)
            dim_slice.end->Checks();
    }
}

Data_Tree IndexExprAST::GetDataTree(bool from_assignment) { 
    return Idxs[0].start->GetDataTree();
}
  


ExitCheckExprAST::ExitCheckExprAST() {}

ChannelExprAST::ChannelExprAST(Parser_Struct *parser_struct, Data_Tree data_type,
                               std::string Name, bool isSelf) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->data_type = data_type;
  this->Name = Name;
  this->isSelf = isSelf;
}

SpawnExprAST::SpawnExprAST(std::vector<std::unique_ptr<ExprAST>> Body, Parser_Struct *parser_struct) : Body(std::move(Body)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
}


AsyncFnPriorExprAST::AsyncFnPriorExprAST() {}
  
void AsyncExprAST::Checks() {
  std::string async_scope = parser_struct->fn() + "_async";
  for (auto pair : typeVars[parser_struct->fn()])
    typeVars[async_scope][pair.first] = pair.second;
  for (auto pair : data_typeVars[parser_struct->fn()])
    data_typeVars[async_scope][pair.first] = pair.second;
}

void SpawnExprAST::Checks() {
  std::string async_scope = parser_struct->fn() + "_spawn";
  for (auto pair : typeVars[parser_struct->fn()])
    typeVars[async_scope][pair.first] = pair.second;
  for (auto pair : data_typeVars[parser_struct->fn()])
    data_typeVars[async_scope][pair.first] = pair.second;
}

void AsyncsExprAST::Checks() {
  std::string async_scope = parser_struct->fn() + "_asyncs";
  for (auto pair : typeVars[parser_struct->fn()])
    typeVars[async_scope][pair.first] = pair.second;
  for (auto pair : data_typeVars[parser_struct->fn()])
    data_typeVars[async_scope][pair.first] = pair.second;

  std::string type = this->Count->GetDataTree().Type;
  if (!in_vec(type, int_types))
    LogErrorC(Line, "asyncs count must be int. Got " + type);
}

  /// AsyncExprAST - Expression class for async.
AsyncExprAST::AsyncExprAST(std::vector<std::unique_ptr<ExprAST>> Body, Parser_Struct *parser_struct)
  : Body(std::move(Body)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}
  
AsyncsExprAST::AsyncsExprAST(std::vector<std::unique_ptr<ExprAST>> Body, std::unique_ptr<ExprAST> Count, Parser_Struct *parser_struct)
  : Body(std::move(Body)), Count(std::move(Count)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}

IncThreadIdExprAST::IncThreadIdExprAST()
{}



Data_Tree SplitParallelExprAST::GetDataTree(bool from_assignment) {
  return Inner_Vec->GetDataTree();
}

SplitParallelExprAST::SplitParallelExprAST(std::unique_ptr<ExprAST> Inner_Vec) : Inner_Vec(std::move(Inner_Vec)) {
}

Data_Tree SplitStridedParallelExprAST::GetDataTree(bool from_assignment) {
  return Inner_Vec->GetDataTree();
}

SplitStridedParallelExprAST::SplitStridedParallelExprAST(std::unique_ptr<ExprAST> Inner_Vec) : Inner_Vec(std::move(Inner_Vec)) {
}
  
  /// FinishExprAST - Expression class for finish/async.
FinishExprAST::FinishExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies,
              std::vector<bool> IsAsync)
        : Bodies(std::move(Bodies)), IsAsync(std::move(IsAsync)) {}
  
  
  
void LockExprAST::Checks() {
    for (auto &body : Bodies)
        body->Checks();
}
  /// LockExprAST
LockExprAST::LockExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies,
            std::string Name)
        : Bodies(std::move(Bodies)), Name(Name) {}

  
  
  
  
MainExprAST::MainExprAST(std::vector<std::unique_ptr<ExprAST>> Bodies)
        : Bodies(std::move(Bodies)) {}
  
  

TemplateAST::TemplateAST(Parser_Struct *parser_struct,
        const std::string &Name, Data_Tree ReturnType,
        std::vector<std::string> Args,
        std::vector<Data_Tree> Types, bool is_op) 
    : parser_struct(parser_struct), Name(Name), ReturnType(ReturnType),
      Args(std::move(Args)), Types(std::move(Types)), IsOperator(is_op){
    
    CArgs = CallArgsTy(this->Types);
    CArgs.template_ast = this;
    CArgs.template_ret = ReturnType;
    CArgs.args = this->Args;
    CArgs.is_op = is_op;
    FnTemplates[Name].push_back(CArgs);
}

  
void PrototypeAST::SetDefaultArgs(std::vector<std::unique_ptr<ExprAST>> Inits) {
    if(Inits.size()==0)
        return;
    int inits = Inits.size();
    int i=Args.size()-inits;
    for (auto &expr : Inits) {
        std::string arg_name = this->Args[i++];
        ArgsInit[Name].emplace(arg_name, std::move(expr));
    }

    // Function_Arg_Count[this->Name] += inits;
    Function_Required_Arg_Count[this->Name] -= inits;


    // Handle positional args
    for (int i=0; i<inits; ++i) {
        auto dts = Types;
        dts.erase(dts.end()-inits, dts.end()-inits+i+1);
        CallArgsTy CArgs_variation = CallArgsTy(dts);
        AddFnVersion(BaseName, CArgs_variation, version);
    }
}
void PrototypeAST::SetDefaultArgs(std::vector<Data_Tree> dts) {
    if(ArgsInit[BaseName].size()==0)
        return;

    ArgsInit[Name] = ArgsInit[BaseName];
    int inits = ArgsInit[Name].size();

    Function_Required_Arg_Count[Name] -= inits;

    int i=0, dts_size = dts.size();
    for(auto &argname : fn_argnames[BaseName]) {
        if (argname=="scope_struct")
            continue;
        if (i++<dts_size)
            continue;
        dts.push_back(Function_Arg_DataTypes[BaseName][argname]);
    }

    // Handle positional args
    for (int i=0; i<inits; ++i) {
        auto _dts = dts;
        _dts.erase(_dts.end()-inits, _dts.end()-inits+i+1);
        CallArgsTy CArgs_variation = CallArgsTy(dts);
        AddFnVersion(BaseName, CArgs_variation, version);
    }
}

void PrototypeAST::SetOp(int ctx_offset) {
    if (IsOperator) {
        if (this->Types.size()==ctx_offset)
            LogErrorS(Line, "Operator function prototype has no args.");
        if (this->Types.size()>ctx_offset+1)
            this->Name = this->Types[ctx_offset].Type +"_" + this->Types[ctx_offset+1].Type + "_" + this->Name;
        else
            this->Name = this->Types[ctx_offset].Type +"_" + this->Name;
        BaseName = this->Name;
        // std::cout << "\n\t\033[33mAS OP" << BaseName << "\033[0m\n\n";
    }
}
  
// Complete Prototype
PrototypeAST::PrototypeAST(Parser_Struct *parser_struct,
              const std::string &Name,
              Data_Tree ReturnType, const std::string &Class,
              const std::string &Method,
              std::vector<std::string> Args,
              std::vector<Data_Tree> Types,
              bool IsOperator, unsigned Prec, bool overwrite)
      : Name(Name), ReturnType(ReturnType),
        Class(Class), Method(Method),
        IsOperator(IsOperator), Args(std::move(Args)), Types(std::move(Types)),
        Precedence(Prec) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;

    BaseName = this->Name;
    bool has_generic=false;


    int ctx_offset = (parser_struct->gpu>0) ? 0 : 1;

    // Get Proto version name

    std::vector<Data_Tree> cargs_types = this->Types;
    // if (Class!="")
    //     cargs_types.insert(cargs_types.begin(), Data_Tree(Class));
    CArgs = CallArgsTy(cargs_types);

    SetOp(ctx_offset);

    if (Class!=""&&begins_with(BaseName, Class))
        ClassNativeMethods[Class].push_back(BaseName);
    



    version = SetFnVersion(this->Name, CArgs, overwrite);
    if (version!=0)
        this->Name += "_"+std::to_string(version);


    std::vector<std::string> arg_names;
     std::vector<std::tuple<std::string,std::string>> layout_dyn_args;
    int arg_count=0; 
    for (auto arg : this->Types) {
        std::string arg_name = this->Args[arg_count++];
        Function_Arg_DataTypes[this->Name][arg_name] = arg;
        arg_names.push_back(arg_name);
        data_typeVars[this->Name][arg_name] = arg;
        typeVars[this->Name][arg_name] = arg.Type;
        CArgs.args.push_back(arg_name);



        if (arg.IsFromArena()) {
          int MemId = (*parser_struct->mem_id)++;
          fn_memid[BaseName][arg_name] = MemId;
          SetMemidDT(this->Name,MemId,arg);
          fn_arg_memid[BaseName][arg_name] = MemId;
          // std::cout << "SET- " << BaseName << ": " << arg_name << " - " << MemId << "\n";
          fn_memid_to_branch[BaseName][MemId] = MemId;
        }


        if (arg.Type=="layout") {
            for(int i=1; i<arg.Nested_Data.size(); ++i)  {
                std::string dyn_arg = arg.Nested_Data[i].Type;
                if (dyn_arg=="smem")
                    continue;
                layout_dyn_args.push_back({arg_name,dyn_arg});
            }
        }
    }

    for(auto &[arg_name,dyn_arg] : layout_dyn_args) {
        data_typeVars[this->Name][arg_name+"_"+dyn_arg]\
            = Data_Tree("int");
        this->Args.push_back(arg_name+"_"+dyn_arg);
        this->Types.push_back(Data_Tree("int"));
    }
    std::vector<std::string> tiles;
    for(auto &[arg_name,dyn_arg] : layout_dyn_args) {
        std::string tile = dyn_arg+"_tile";
        if (in_vec(tile,tiles)) continue;
        tiles.push_back(tile);
        data_typeVars[this->Name][tile] = Data_Tree("int");
        this->Args.push_back(tile);
        this->Types.push_back(Data_Tree("int"));
    }



    parser_struct->memid_arg_offset=(this->Name=="__anon_expr")
        ? OM_start_offset : *parser_struct->mem_id;


    fn_argnames[this->Name] = std::move(arg_names);
    int required_args = arg_count-ctx_offset;
    Function_Required_Arg_Count[this->Name] = required_args; // Desconsider scope_struct
    Function_Arg_Count[this->Name] = required_args;

    fn_ret_dt[this->Name] = ReturnType;
    CArgs.template_ret = ReturnType;


    if (ends_with(this->Name, "_prebuild")) {
        prebuild_functions.push_back(this->Name);
    }

    parser_struct->has_compiled_args = Fn_Compiled_Args.count(this->Name)>0;
}

const std::string &PrototypeAST::getName() const { return Name; }
const std::string &PrototypeAST::getClass() const { return Class; }
const std::string &PrototypeAST::getMethod() const { return Method; }





unsigned PrototypeAST::getBinaryPrecedence() const { return Precedence; }



Data_Tree ViewExprAST::GetDataTree(bool from_assignment) {
    return Data_Tree("str");
}
    
void ViewExprAST::Checks() {
    LHS->Checks();
    RHS->Checks();
    std::string R_Type = this->RHS->GetDataTree().Type;
    if(R_Type!="int") {
        if (!in_vec(R_Type, int_types))
            LogErrorS(Line, "Tried to set view size as " + R_Type);
        else
            has_R_cast=true;
    }
  MemId = (*parser_struct->mem_id)++;
  fn_memid_to_expr[parser_struct->base_name][MemId] = this;
} 
std::vector<int> ViewExprAST::GetMemId() {
    return {MemId};
}

ViewExprAST::ViewExprAST(std::unique_ptr<ExprAST> LHS,
                std::unique_ptr<ExprAST> RHS, Parser_Struct *parser_struct) \
            : LHS(std::move(LHS)), RHS(std::move(RHS)) {
    this->parser_struct = parser_struct;
    Line = parser_struct->line;
}


Nameable *Nameable::InnerMost() {
  if (Inner->Depth==0)
    return this;
  return Inner->InnerMost(); 
}
Nameable *Nameable::Obj() {
  if (Inner->Depth==1)
    return this;
  return Inner->Obj(); 
}


std::string Nameable::GetLibCallee() {
  if (Inner->Depth==0)
    return Name;
  return Inner->GetLibCallee() + "__" + Name;
}


bool has_slice(std::vector<DimSlice> &indices) {
    bool has_slice = false;
    for (auto &idx : indices)
        has_slice |= idx.is_slice;
    return has_slice;
}

Data_Tree NameableIdx::GetLayoutDT(Data_Tree dt, bool from_assignment) {
    if (from_assignment||IsTile)
        return dt;

    auto dims = dt.FilterLayoutDims();

    if (Idx->Idxs.size()==dims.size())
        return dt.Nested_Data[0];

    return dt;
}

Data_Tree NameableIdx::GetDataTree(bool from_assignment) {

  Data_Tree inner_dt = Inner->GetDataTree();
  const std::string &compound_type = inner_dt.Type;

  if (in_vec(compound_type, {"charv","str"}))
      return Data_Tree("char");
 
  if(Idx_Fn_Return.count(compound_type+"_Idx")) {
    LogBlue("HAS RETURN " + compound_type + "_Idx");
    std::exit(0);
    return Data_Tree(Idx_Fn_Return[compound_type+"_Idx"]);
  }


  if(fn_ret_dt.count(compound_type+"_Idx")) {
    FunctionChecks(compound_type+"_Idx");


    LogBlue(compound_type + "_Idx return:");
    fn_ret_dt[compound_type+"_Idx"].Print();

    return fn_ret_dt[compound_type+"_Idx"];
  }
  
  auto &indices = Idx->Idxs;



  if (!from_assignment&&(inner_dt.is_array||inner_dt.is_buffer))
      return Data_Tree(inner_dt.Type);

  
  if (from_assignment || has_slice(indices) ||\
          !in_vec(compound_type, compound_tokens))
    return inner_dt; 


  if(compound_type=="tuple") {
    if (IntExprAST *expr = dynamic_cast<IntExprAST*>(Idx->Idxs[0].start.get())) {

      int idx = expr->Val;
      if (idx>=inner_dt.Nested_Data.size())
        LogErrorS(Line, "Tuple index out of range. Index at: " + std::to_string(idx) + ", but the tuple size is " + std::to_string(inner_dt.Nested_Data.size()));

      return Data_Tree(inner_dt.Nested_Data[idx].Type);
    } else
      LogErrorS(Line, "Can only index tuple with a constant integer.");
  } 


  if(compound_type=="map")
    return inner_dt.Nested_Data[1];

  
  return inner_dt.Nested_Data[0];
}
void NameableIdx::Checks() {
    Idx->Checks();
    Inner->Checks();
    GetDataTree();
}



Data_Tree NameableLLVMIRCall::GetDataTree(bool from_assignment) {
  if (Callee=="pow"||Callee=="sqrt")
    return Data_Tree("float");

  return Data_Tree("unk");
}

NameableLLVMIRCall::NameableLLVMIRCall(Parser_Struct *parser_struct, std::unique_ptr<Nameable> Inner, std::vector<std::unique_ptr<ExprAST>> Args) : Nameable(parser_struct), Args(std::move(Args)) {
  this->Inner = std::move(Inner);
  this->Inner->IsLeaf = false;
  this->isSelf = this->Inner->isSelf;

  Depth = this->Inner->Depth;
  Callee = this->Inner->Name;
  // if (in_str(Callee, vararg_methods))
  // {
  //   if (Callee=="zip") {
  //     GetDataTree();
  //     this->Args.push_back(std::make_unique<NullPtrExprAST>());
  //   }
  //   else
  //     this->Args.push_back(std::make_unique<IntExprAST>(TERMINATE_VARARG));
  // }
}




Data_Tree NameableCall::GetDataTree(bool from_assignment) {
   Checks();


  if(is_tile) {
    Data_Tree dt = this->Inner->GetDataTree();
    if (auto *stmt = dynamic_cast<NameableIdx*>(this->Inner.get())) {
        for(auto &idx : stmt->Idx->Idxs) {
            std::string tile_str;
            if (auto *tile_expr = dynamic_cast<IntExprAST*>(idx.start.get()))
                tile_str = std::to_string(tile_expr->Val);
            else
                tile_str = idx.start->GetName();
            dt.Tiles.push_back(tile_str);
        }
    }
    return dt;
  }

  if(is_first_citizen) {
    data_type = this->Inner->GetDataTree().Nested_Data[0];
    return data_type;
  }

  Data_Tree ret = fn_ret_dt[Callee];

   

  std::string callee = (begins_with(Callee, "map_keys")) ? "map_keys" : Callee;
  callee = (begins_with(callee, "map_values")) ? "map_values" : callee;

  if (function_return_overwrite.count(callee)>0)
    ret = function_return_overwrite[callee](parser_struct, Args);
  if (method_return_overwrite.count(callee)>0)
    ret = method_return_overwrite[callee](parser_struct, Args, Inner);
  



  std::string ret_type = ret.Type;

  if(Callee=="map_keys") {
    Data_Tree return_dt = Data_Tree("array");
    return_dt.Nested_Data.push_back(Inner->GetDataTree().Nested_Data[0]);
    ret = return_dt;
  }
  if(Callee=="map_values") {
    Data_Tree return_dt = Data_Tree("array");
    return_dt.Nested_Data.push_back(Inner->GetDataTree().Nested_Data[1]);
    ret = return_dt;
  }
    

  if(Callee=="zip") {

    Data_Tree return_dt = Data_Tree("list");
    return_dt.Nested_Data.push_back(Data_Tree("list"));

    for(int i=0; i<Args.size(); ++i) {

      std::string type = Args[i]->GetDataTree().Nested_Data[0].Type;
      return_dt.Nested_Data[0].Nested_Data.push_back(Data_Tree(type));
    }

    ret = return_dt;
  }

  data_type = ret;
  ReturnType = ret.Type;
  ret.is_own = fn_with_owned_ret.count(Callee)>0;
  return ret;
}



Data_Tree Nameable::GetDataTree(bool from_assignment) {  
  if(IsUnique||IsOwnedUnique)
      return Data_Tree(Name);
  


  if(Depth==1) {
    if(Name=="self")
        data_type = Data_Tree(parser_struct->class_name);
    else if(in_vec(Name, primary_data_tokens))
        data_type = Data_Tree(Name);
    else if(data_typeVars[parser_struct->fn()].find(Name)!=data_typeVars[parser_struct->fn()].end()) {
        data_type = data_typeVars[parser_struct->fn()][Name];
        // std::cout << "RETURN TYPE: " << data_type.Type << "\n";
        return data_type;
    }
    else if(fn_ret_dt.count(Name)>0||function_return_overwrite.count(Name)>0) {
        data_type = Data_Tree("function");
        return data_type;
    }
    else if (in_vec(Name, int_fn_values))
        data_type = Data_Tree("int");
    else if (in_vec(Name,{"exp","ln","cos","sin"}))
        data_type = Data_Tree("any");
    else if (IsPositionalArg(parser_struct, Name)) {
        data_type = Data_Tree("any");
        return data_type;
    } else if (parser_struct->cvalues.ints.count(Name)>0)
        return Data_Tree("int");
    else if (FnTemplates.count(Name)>0)
        return Data_Tree("generic_fn");
    else {
        bt(10);
        std::cout << "variables: " << "\n";
        for(auto &[name, dt] : data_typeVars[parser_struct->fn()]) {
            std::cout << "\nvar  " << name << "\n\t";
            dt.Print();

        }
        LogErrorS(Line, "Could not find variable " + Name + " on scope " + parser_struct->fn() + ".");
        data_type = Data_Tree("any"); // this allows to proceed with error checking
    }
    return data_type;
  }
  
  std::string scope = Inner->GetDataTree().Type;
  
  if(data_typeVars[scope].find(Name)!=data_typeVars[scope].end())
    data_type = data_typeVars[scope][Name];
  else if (Name=="tid"||Name=="tN")
      data_type = Data_Tree("int");
  else {
    LogErrorS(Line, "Could not find attribute " + Name + " on scope " + scope+". Depth: " + std::to_string(Depth));
    data_type = Data_Tree("any");
  }

  return data_type;
}





Nameable::Nameable(Parser_Struct *parser_struct) {
  this->parser_struct = parser_struct;
  this->Line = parser_struct->line;
}

Nameable::Nameable(Parser_Struct *parser_struct, std::string Name, int Depth) : Depth(Depth) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->Name = Name;
  this->isAttribute = Depth>1;
  this->isSelf = (Depth==1&&Name=="self");
  this->Line = parser_struct->line;
}

Nameable::Nameable(Parser_Struct *parser_struct, std::string Name, int Depth, bool IsUnique, bool IsOwnedUnique) : Depth(Depth), IsUnique(IsUnique), IsOwnedUnique(IsOwnedUnique) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
  this->Name = Name;
  this->isAttribute = Depth>1;
  this->isSelf = (Depth==1&&Name=="self");
  this->Line = parser_struct->line;
  if (IsUnique && !in_vec(Name, Global_Uniques)) {
    Global_Uniques.push_back(Name);
    if (in_vec(Name, Global_Owneds))
        LogErrorC(Line, "Cannot allocate a global as both GC arena and owned ($ and &)");
    FunctionChecks(Name+"___init__");
  }
  if (IsOwnedUnique && !in_vec(Name, Global_Owneds)) {
    Global_Owneds.push_back(Name);
    if (in_vec(Name, Global_Uniques))
        LogErrorC(Line, "Cannot allocate a global as both GC arena and owned ($ and &)");
    FunctionChecks(Name+"___init__");
  }
}


NameableIdx::NameableIdx(Parser_Struct *parser_struct, std::unique_ptr<Nameable> Inner, std::unique_ptr<IndexExprAST> Idx, bool IsBracket) : Nameable(parser_struct), Idx(std::move(Idx)), IsBracket(IsBracket) {
  this->Inner = std::move(Inner); 
  this->Inner->Parent = this;
  this->Inner->IsLeaf = false;
  this->isSelf = this->Inner->isSelf;
  this->Inner->Parent = this;
  // Depth = this->Inner->Depth;
}

void Nameable::AddNested(std::unique_ptr<Nameable> Inner) {
  this->Inner = std::move(Inner);
  this->Inner->IsLeaf = false;
  this->isSelf = this->isSelf||this->Inner->isSelf;
  this->Inner->Parent = this;


  if (this->Depth==2&&this->isSelf&&ends_with(parser_struct->fn(), "__init__")) {
      ctor_init_vars[parser_struct->class_name].push_back(this->Name);
  }
}

NameableRoot::NameableRoot(Parser_Struct *parser_struct) : Nameable(parser_struct) {
  Depth = 0;
  Name = "";
}


std::unique_ptr<ExprAST> Nameable::Copy() {
    return nullptr;
}


NameableCall::NameableCall(Parser_Struct *parser_struct, std::unique_ptr<Nameable> Inner, std::vector<std::unique_ptr<ExprAST>> Args, CallArgsTy CompiledArgsVec) : Nameable(parser_struct), CompiledArgsVec(CompiledArgsVec) {
  this->Args=std::move(Args);
  this->Line = parser_struct->line;
  this->Inner = std::move(Inner);
  this->Inner->Parent = this;
  this->Inner->IsLeaf = false;
  this->isSelf = this->Inner->isSelf;
  
  Depth = this->Inner->Depth;
  Callee = this->Inner->Name;
  
  if (Depth==1 && lib_function_remaps.count(Callee)>0)
    Callee = lib_function_remaps[Callee];

  for (auto &arg : this->Args)
      arg->Parent = this;

  this->Inner->Parent = this;
}


bool NameableCall::GetNeedGCSafePoint() {
    return true;
}

void Nameable::SetAlias() {
  if (Depth>1||isSelf)
      return;

  std::string fn = parser_struct->base_name;

  int memid = Memids[0];
  Aliases.clear();
  Aliases = {memid};
  if (memid==OM_non_obj)
      return;
  // std::cout << "got memid: " << fn << ": " << Name << "|" << memid << "\n";

  for(auto &alias_v : fn_memid_alias[fn][memid]) {
    for(auto &alias : alias_v) {
      // std::cout << "alias: " << alias << "\n";
      Aliases.push_back(alias);
    }
  }
}

void Nameable::Checks() {
  if (checked)
    return;

  if (Depth==1&&fn_ret_dt.count(Name)>0) // first-class function
    FunctionChecks(Name);
  

  checked=true;
  if (IsUnique||IsOwnedUnique) {
    int memid;
    if (fn_global_to_memid[parser_struct->base_name].count(Name)==0) {
        memid = (*parser_struct->mem_id)++;
        fn_global_to_memid[parser_struct->base_name][Name] = memid;
    } else
        memid = fn_global_to_memid[parser_struct->base_name][Name];
    Memids[0] = memid;
    fn_memid_to_expr[parser_struct->base_name][memid] = this;

    if (IsOwnedUnique) {
        int ownedid;
        if (fn_global_to_ownedid[parser_struct->base_name].count(Name)==0) {
            ownedid = (*parser_struct->owned_id)++;
            fn_global_to_ownedid[parser_struct->base_name][Name] = ownedid;
        } else
            ownedid = fn_global_to_ownedid[parser_struct->base_name][Name];
        Ownedids[0] = ownedid;
    }

    FunctionChecks(Name+"___init__");
  } else {
    Memids[0] = GetMemId()[0];
    Ownedids[0] = GetIsOwned();
  }




  SetAlias();
}


void NameableCall::Checks() {
  if (checked)
    return;
  checked=true;


  // methods/lib callee
  if(Depth>1) {    
    std::string inner_most_name = this->Inner->InnerMost()->Name;

    if (in_str(inner_most_name, imported_libs)) {
      FromLib=true; //example_lib.sum  
      Callee = this->Inner->GetLibCallee();
    }
    else {
      Data_Tree inner_dt = this->Inner->Inner->GetDataTree();
      if(data_typeVars[inner_dt.Type].find(Callee)!=data_typeVars[inner_dt.Type].end()) { // self.linear1(x)  
        Callee = UnmangleVec(data_typeVars[inner_dt.Type][Callee]);
      }
      else { // x.view()
        Inner = std::move(Inner->Inner);
        Inner->Parent = this;
        std::string inner_ty = UnmangleDT_Call(inner_dt); 
        Callee = inner_ty + "_" + Callee;
      }
    } 
  }



  if (!in_vec(Callee, {"i8", "i64", "i16", "int"})) {
      Data_Tree fdt = this->Inner->GetDataTree();
      is_first_citizen = fdt.Type=="Function";
  }

  // specify array type
  if(in_vec(Callee, {"array_shuffle", "array_print", "array_prod", "array_mean", "array_sum", "array_std"})) {
    std::string arrType = this->Inner->GetDataTree().Nested_Data[0].Type;
    if (!in_vec(arrType, primary_data_tokens)&&arrType!="str")
        arrType="void";
    Callee = Callee + "_" + arrType;
  }


  if(Callee=="exp")
      Callee="llvmexp";
  if(Callee=="ln")
      Callee="llvmln";
  if(Callee=="cos")
      Callee="llvmcos";
  if(Callee=="sin")
      Callee="llvmsin";

  if(Callee=="map_keys") {
    std::string map_ty = this->Inner->GetDataTree().Nested_Data[0].Type;
    map_ty = (ClassSize.count(map_ty)>0) ? "void_ptr" : map_ty;
    Callee += "_" + map_ty;
  }
  if(Callee=="map_values") {
    std::string map_ty = this->Inner->GetDataTree().Nested_Data[1].Type;
    map_ty = (ClassSize.count(map_ty)>0) ? "void_ptr" : map_ty;
    Callee += "_" + map_ty;
  }
  if(Callee=="map_has") {
    std::string map_ty = this->Args[0]->GetDataTree().Type;
    map_ty = (ClassSize.count(map_ty)>0) ? "void_ptr" : map_ty;
    Callee += "_" + map_ty;
  }
  if(Callee=="map_get") {
    std::string value_ty = this->Inner->GetDataTree().Nested_Data[1].Type;
    if (!in_vec(value_ty,primary_data_tokens)&&!in_vec(value_ty,compound_tokens))
        value_ty = "any";
    Callee += "_" + this->Args[0]->GetDataTree().Type + "_" + value_ty;
  }





    
  if (Callee=="array_append") {
      if (auto *idx_stmt = dynamic_cast<NameableIdx*>(this->Inner.get()))
          idx_stmt->IsAppend=true;
  }


  if (this->Inner) {
    if (auto *idx_stmt = dynamic_cast<NameableIdx*>(this->Inner.get())) {
        Data_Tree inner_dt = this->Inner->GetDataTree(true);
        is_tile=inner_dt.IsBuffered();
        idx_stmt->IsTile=is_tile;
        if (is_tile) {
            int args_size = Args.size();
            int idxs_size = idx_stmt->Idx->Idxs.size();
            if (args_size!=idxs_size)
                LogErrorS(Line, "Tile size requires idxs equal to the number of tile");
            if (!idx_stmt->IsBracket&&inner_dt.Type!="layout")
                LogErrorS(Line, "Type " + inner_dt.Type + " works only with bracket tiling.");

        }
    }
  }


  // vararg
  if (in_vec(Callee, vararg_methods)&&!in_vec(Callee, {"print", "printl"})) {
      std::string last_arg = fn_argnames[Callee][fn_argnames[Callee].size()-1];
      if (Function_Arg_Types[Callee][last_arg]=="int")
          this->Args.push_back(std::make_unique<IntExprAST>(TERMINATE_VARARG));
      else
          this->Args.push_back(std::make_unique<StringExprAST>(parser_struct,"TERMINATE_VARARG"));
  }
 
  is_nsk_fn = in_str(Callee, native_methods);
  int sent_args = this->Args.size();
  bool is_native_method=false, is_method=false;
  if(Depth>1 && !FromLib) {
      sent_args++;
      Data_Tree inner_dt = this->Inner->GetDataTree();
      std::string first_arg_dt = inner_dt.Type; 
      // check is data method

      is_method = (begins_with(Callee, first_arg_dt) && (!in_str(first_arg_dt, primary_data_tokens))||inner_dt.IsAnyComposite());        
      is_native_method = (ClassNativeMethods.count(first_arg_dt)>0&&in_vec(Callee, ClassNativeMethods[first_arg_dt]));
      is_nsk_fn = is_nsk_fn ||\
       (!is_native_method&&is_method);        
      // is_nsk_fn = is_nsk_fn ||\
       // (Classes.count(first_arg_dt)==0&&begins_with(Callee, first_arg_dt) && !in_str(first_arg_dt, primary_data_tokens));        
  }


  has_obj_overwrite = (Depth>1&&!FromLib&&!is_nsk_fn);

  bool is_obj = (Depth>1&&!FromLib&&is_nsk_fn); 

  if(is_obj)
      arg_type_check_offset++;
  if (gpu_fn.count(Callee)>0||gpu_ffi.count(Callee))
      arg_type_check_offset--;



  if (is_obj||(is_method&&!is_native_method)) {
    // if(begins_with(Callee, "layout")||begins_with(Callee, "flash")) {
    //   std::cout << Callee << " push " << "\n";
    //   Inner->GetDataTree().Print();
    // }
      Types.push_back(Inner->GetDataTree());
  }
  for (auto &arg : Args) {
    // if(begins_with(Callee, "layout")||begins_with(Callee, "flash")) {
    //   std::cout << Callee << " push " << "\n";
    //   arg->GetDataTree().Print();
    // }
      Types.push_back(arg->GetDataTree());

  }
  CArgs = CallArgsTy(Types);
  CArgs.cvalues = GetSubmitedCValues();


  if (Callee=="array_copy"&&Inner->GetIsOwned()!=OM_non_obj)
      Callee = "array_copy_own";


  bool needs_version =\
        !(in_vec(Callee, vararg_methods)
        ||Callee=="Unnamed"
        ||data_typeVars[parser_struct->fn()].count(Callee)>0
          &&data_typeVars[parser_struct->fn()][Callee].Type=="Function");

  if(fn_ret_dt.count(Callee)>0)
      CArgs.template_ret = fn_ret_dt[Callee];

  // Check for Generics
  BaseCallee = Callee;
  if (needs_version) {
      
      Callee = SolveTemplate(parser_struct, Line, Inner->GetIsOwned()!=OM_non_obj, Callee, CArgs);
      if (Callee!=BaseCallee && gpu_fn.count(BaseCallee)>0)
        gpu_fn[Callee] = 1;


      TemplateSolveCompiledArgs(Callee, BaseCallee);

      fn_deps[parser_struct->fn()].push_back(Callee);
  }

  CallArgsTy dyn_types = CallArgsTy(Types);
  for(auto &arg : Args) {
    arg->Checks();
    dyn_types.args.push_back(arg->GetName());
  }



  bool found=false;
  DynamicArgs = std::move(GetDynamicArgs(parser_struct, Line, Callee,
                               dyn_types, found, false));
  // GetLayoutTiles(Callee, Types, CArgs, DynamicArgs);


  MemId = (!in_vec(Callee,{"printmemid","printctaken"}))
      ? (*parser_struct->mem_id)++ : 0;

  SetMemidDT(parser_struct->fn(),MemId, GetDataTree());
  fn_memid_to_expr[parser_struct->base_name][MemId] = this;

  if (!check_branch.IsNull())
    fn_conditional_created_memid[parser_struct->base_name].push_back(MemId);


  if (fn_with_owned_ret.count(Callee)>0) {
      OwnedId = (*parser_struct->owned_id)++;
  }
}



PositionalArgExprAST::PositionalArgExprAST(Parser_Struct *parser_struct, const std::string & ArgName, std::unique_ptr<ExprAST> Inner)
    : ArgName(ArgName), Inner(std::move(Inner)) {
  this->parser_struct = parser_struct;
  Line = parser_struct->line;
}

Data_Tree PositionalArgExprAST::GetDataTree(bool from_assignment) {
    return Inner->GetDataTree(false);
}

void FunctionChecks(std::string fn_name) {

    // if (begins_with(fn_name, "layout"))
    // std::cout << "&&&&&&&FunctionChecks " << TheJIT->fn_map.count(fn_name) << "|" << GpuFunctions.count(fn_name) << "|" << Template_FnAST.count(fn_name) << " | " <<  fn_name << " ==== " << in_vec(fn_name, fn_called) << "\n";


    FunctionAST *fn;
    if (TheJIT->fn_map.count(fn_name)>0) {
        fn = TheJIT->fn_map[fn_name];
    } else if (GpuFunctions.count(fn_name)) {
        fn = GpuFunctions[fn_name].get();
    // } else if (Template_FnAST.count(fn_name)) {
    //     fn = Template_FnAST[fn_name].begin()->second;
    } else
        return;
    // std::cout << "FunctionChecks " << TheJIT->fn_map.count(fn_name) << "|" << GpuFunctions.count(fn_name) << " | " <<  fn_name << "\n";
    // std::cout << "check ok " << fn_name << ", in vec: " <<in_vec(fn_name, fn_called) << "\n";

    if (in_vec(fn_name, fn_called))
       return;
    fn_called.push_back(fn_name);

    fn->Body[0]->sfn(fn_name);
    check_branch = ExprBranch();

    for (auto &body : fn->Body) {
        body->Traverse([&fn_name](ExprAST *node) {
              node->Checks();
        });
    }
}




// void FunctionChecks(std::string fn_name) {
//     if (TheJIT->fn_map.count(fn_name)>0) {
//       if (in_vec(fn_name, fn_called))
//            return;
//       fn_called.push_back(fn_name);
//
//       FunctionAST *fn = TheJIT->fn_map[fn_name];
//       fn->Body[0]->sfn(fn_name);
//       check_branch = ExprBranch();
//
//       for (auto &body : fn->Body) {
//         body->Traverse([&fn_name](ExprAST *node) {
//               node->Checks();
//         });
//       }
//     }
// }
//
//

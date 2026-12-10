// Edge cases
//
// -- cannot define memid
//
// if true
//     x = own b()
// else
//     x = own c()
// # Here, memid is compile-time. It cannot branch.
// # Cannot detect whether b or c moves


#include "escape_analysis.h"
#include "include.h"
#include "modules.h"
#include "ownership/include.h"
#include "expressions.h"
#include "logging.h"
#include "scope.h"
#include <cstdint>
#include <cstdlib>
#include <execution>
#include <iterator>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>



std::unordered_map<std::string,std::vector<std::tuple<int, Data_Tree, Value*, int>>> OwnedValues;
std::unordered_map<std::string,std::vector<Value*>> OwnedsCleared;


inline void ClearOne(Value *scope_struct, std::string base_fn, std::string fn,
                int memid, Data_Tree dt, Value *ptr,
                int owned_type) {
    if (owned_type==3||fn_borrows[base_fn].count(memid)>0) // transfered
        return;

    // bool is_conditional = ctakens.count(fn)>0&&ctakens[fn].count(memid)>0; 

    // p2t("clear one" + fn + ": " + std::to_string(memid) + ", type: " + std::to_string(owned_type));

    if (!in_vec(ptr, OwnedsCleared[fn])) {
        Disown(scope_struct, dt, ptr);
    }

    if (owned_type==2) // possible borrow mem for returned 
        call("free", {ptr});

    // p2t("Return clear: "+ dt.Type);
    // call("_quit_",{scope_struct});
}
inline void Clear_Fn_Owned_Values(Value *scope_struct,
        Parser_Struct *parser_struct,
        std::vector<Value *> &returned_values) {
    std::string fn = parser_struct->fn();
    std::string base_fn = parser_struct->base_name;
    Value *previous_obj = get_scope_obj(scope_struct);
    for (auto &[memid, dt, ptr, owned_type] : OwnedValues[fn]) {
        if (in_vec(ptr, returned_values))
            continue;
        ClearOne(scope_struct, base_fn, fn, memid, dt, ptr, owned_type);
    }
    set_scope_obj(scope_struct, previous_obj);
}
void Clear_Fn_Owned_Values(Value *scope_struct, Parser_Struct *parser_struct) {
    std::string fn = parser_struct->fn();
    std::string base_fn = parser_struct->base_name;
    Value *previous_obj = get_scope_obj(scope_struct);
    for (auto &[memid, dt, ptr, owned_type] : OwnedValues[fn]) {
        ClearOne(scope_struct, base_fn, fn, memid, dt, ptr, owned_type);
    }
    set_scope_obj(scope_struct, previous_obj);
}



void GetScopeOwnedValues(ExprAST *expr,
        std::vector<std::pair<Data_Tree,Value*>> &owneds) {
    if(has_body(expr)) return;

    if (auto *new_expr = dynamic_cast<NewExprAST*>(expr)) {
        if (new_expr->MemoryType>0)
            owneds.push_back({Data_Tree(new_expr->DataName), new_expr->ptr});
    }
}





void FreeOwnedPool(Value *scope_struct, Parser_Struct *parser_struct) {
  if (!parser_struct||!scope_struct)
    return;
  if (!parser_struct->has_owned_pool)
    return;


  // p2t("free pool " + parser_struct->fn());
  // call("print_void_ptr", {get_scope_owned_pool(scope_struct)});
  call("free", {
    get_scope_owned_pool(scope_struct)
  });
}

void FreeOwnedPoolRet(Value *scope_struct, Parser_Struct *parser_struct, std::vector<Value *> &returned_values) {
  Clear_Fn_Owned_Values(scope_struct, parser_struct, returned_values);
  FreeOwnedPool(scope_struct, parser_struct);
}








int ExprAST::GetIsOwned() {
    return OM_non_obj;
}
int NewExprAST::GetIsOwned() {
    return OwnedId;
}
int UnaryExprAST::GetIsOwned() {
    return Operand->GetIsOwned();
}
int BinaryExprAST::GetIsOwned() {
    // return LHS->GetIsOwned() || RHS->GetIsOwned();
    if (OwnedId!=OM_non_obj)
        return OwnedId;
    int id = RHS->GetIsOwned();
    if (id>=0) return id;
    id = LHS->GetIsOwned();
    if (id>=0) return id;
    return OM_non_obj;
}




int Nameable::GetIsOwned() {
    // Check Depth 1 owned for borrowed
    if (Depth>1)
        return Inner->GetIsOwned();
    if (Ownedids[0]!=OM_non_obj)
        return Ownedids[0];
    if (IsOwnedUnique)
        return OM_self_obj;
    if (Name=="self"&&parser_struct->self_obj_owned) {
        // std::cout << "\n\t\033[33mSELF OWNED: " << parser_struct->fn() << "\033[0m\n\n";
        return OM_self_obj;
    }

    std::string scope = parser_struct->fn();

    if (function_owns[scope].count(Name)==0)
        return OM_non_obj;
    // std::cout << "(owned) " << scope << " | " << Name << ": " << function_owns[scope].count(Name) << "\n";
    return function_owns[scope][Name];
}
int NameableIdx::GetIsOwned() {
    if (Ownedids[0]!=OM_non_obj)
        return Ownedids[0];
    return Inner->GetIsOwned();
}
int NameableCall::GetIsOwned() {
    // allocates return
    if (OwnedPoolOffset>=0||OwnedId != OM_non_obj)
        return OwnedId;
    // returns into reserved memory
    // if (function_callee_escapes.count(Callee)>0)
    //     return OM_self_obj;
    return OM_non_obj;
}






















void GetOwnedValues(ExprAST *expr, Value *scope_struct,
        std::string base_name, std::string fn_name, int &last_offset) {
    if (auto *new_expr = dynamic_cast<NewExprAST*>(expr)) {
        int owned_id = new_expr->GetIsOwned();
        if (new_expr->MemoryType>0) {
            if(in_vec(owned_id,function_escapes[fn_name]))
                fn_owned_ret_memory[fn_name][owned_id] = get_scope_escape_retoffset(scope_struct);
            else if(!fn_borrows[base_name].count(new_expr->GetMemId()[0])) {
                new_expr->OwnedPoolOffset = last_offset;
                last_offset += ClassSize[new_expr->DataName];
            }
        }
        return;
    }

    //todo: do for binop
    if (auto *callexpr = dynamic_cast<NameableCall*>(expr)) {
        std::string callee = callexpr->Callee;
        int owned_id = callexpr->OwnedId;
        
        if(owned_id==OM_non_obj||in_vec(owned_id,function_escapes[fn_name]))
            return;

        int memid = callexpr->MemId;
        if (fn_borrows[base_name].count(memid)!=0)
            return;

        int size = function_own_ret_count[callee];
        callexpr->OwnedPoolOffset = last_offset;
        callexpr->OwnedPoolCap = size;
        last_offset += size * ClassSize[callexpr->GetDataTree().Type];
        return;
    }
}


void SetFnOwn(Parser_Struct *parser_struct, Value *scope_struct,
        std::string base_name, std::string fn_name, 
        std::vector<std::unique_ptr<ExprAST>> &Body) {

    if (fn_ret_dt.count(fn_name)>0) {
        parser_struct->borrow_ret = fn_ret_dt[fn_name].is_borrow;
        // if(parser_struct->borrow_ret)
        //     LogBlue("RET AS BORROW " + fn_name);
    }

    // Set own pool
    int last_offset=0;
    for (auto &body : Body) {
        body->Traverse([&last_offset, &scope_struct, base_name, fn_name](ExprAST *node) {
            GetOwnedValues(node, scope_struct, base_name, fn_name, last_offset);
        });
    }
    bool has_owned_pool = last_offset>0;

    if (has_owned_pool) {
        // LogBlue("=="+parser_struct->fn() + " has offset " + std::to_string(last_offset));
        parser_struct->has_owned_pool = true;
        Value *ownedpool = callret("malloc", {const_int(last_offset)});
        set_scope_owned_pool(scope_struct, ownedpool);
        // p2t("    SEt pool " + parser_struct->fn());
        // call("print_void_ptr", {get_scope_owned_pool(scope_struct)});
        fn_with_pool[parser_struct->fn()] = 1;
    }
}




//call
void SetToBorrowedRet(Parser_Struct *parser_struct, 
         NameableCall *callexpr,
         std::vector<std::tuple<int,int,std::string>> &partialtakes) {
    std::string callee = callexpr->Callee;
    std::string base_callee = callexpr->BaseCallee;
    CallArgsTy CArgs = callexpr->CArgs;
    CArgs.template_ret.is_borrow=true;
    bool found = false;

    std::string prev_callee = callee;
    callee = GetFnVersion(parser_struct, base_callee, CArgs, found, true, true);
    if (!found) {
        std::vector<std::string> argnames;
        for (auto &argname : fn_argnames[callee]) {
            if (argname=="scope_struct")
                continue;
            argnames.push_back(argname);
        }
        CArgs.args = argnames;
        CArgs.partialtakes = partialtakes;
         
        FunctionAST *fn_ast = TheJIT->fn_map[base_callee];
        Template_FnAST[base_callee][CArgs] = fn_ast;
        // std::cout << "SetToBorrowedRet " << callee << "\n";
        callee = GenTemplate(parser_struct, base_callee, CArgs, found);
        // std::cout << "\n\t\033[33m<<<<<<<<<<<>>>>>>>>>" << callee << "\033[0m\n\n";
        
        for (auto &body : fn_ast->Body) {
          body->TraversePost([parser_struct, &callee, &partialtakes](ExprAST *node) {
            if (auto *nestedcall = dynamic_cast<NameableCall*>(node)) {
                std::string nestedcallee = nestedcall->Callee;
                int owned_id =  nestedcall->OwnedId;
                // std::cout << ">> " << nestedcallee << " | " << in_vec(owned_id,function_escapes[callee]) << "\n"; 
                if (in_vec(owned_id, function_escapes[callee])) {
                    partialtakes.clear();
                    SetToBorrowedRet(parser_struct, nestedcall, partialtakes);
                }
            }
          });
        }
    }
    callexpr->Callee = callee;
}




//Operation
void SetToBorrowedRet(Parser_Struct *parser_struct, 
         BinaryExprAST *callexpr,
         std::vector<std::tuple<int,int,std::string>> &partialtakes) {
    std::string callee = callexpr->Operation;
    std::string base_callee = callexpr->BaseOperation;
    CallArgsTy CArgs = callexpr->CArgs;
    CArgs.template_ret.is_borrow=true;
    bool found = false;
    callexpr->IsSpecialization=true;

    std::string prev_callee = callee;
    callee = GetFnVersion(parser_struct, base_callee, CArgs, found, true, true);
    callexpr->partialtakes[callee] = partialtakes;
    if (!found) {
        std::vector<std::string> argnames;
        for (auto &argname : fn_argnames[callee]) {
            if (argname=="scope_struct")
                continue;
            argnames.push_back(argname);
        }
        CArgs.args = argnames;
        CArgs.partialtakes = partialtakes;
         
        FunctionAST *fn_ast = TheJIT->fn_map[base_callee];
        Template_FnAST[base_callee][CArgs] = fn_ast;

        if (FnLastVersion.count(callee)==0)
            FnLastVersion[callee] = 1;

        // std::cout << "set to borrowed ret " << callee << "\n";
        callee = GenTemplate(parser_struct, base_callee, CArgs, found);
        callexpr->partialtakes[callee] = partialtakes;
        // std::cout << "\n\t\033[33m<<<<<<<<<<<>>>>>>>>>" << callee << "\033[0m\n\n";
        

        for (auto &body : fn_ast->Body) {
          body->TraversePost([parser_struct, &callee, &partialtakes](ExprAST *node) {
            if (auto *nestedcall = dynamic_cast<NameableCall*>(node)) {
                std::string nestedcallee = nestedcall->Callee;
                int owned_id =  nestedcall->OwnedId;
                if (in_vec(owned_id, function_escapes[callee])) {
                    partialtakes.clear();
                    SetToBorrowedRet(parser_struct, nestedcall, partialtakes);
                }
            }
          });
        }
    }
    callexpr->Operation = callee;
}



void GetOwnedRet(Parser_Struct *parser_struct,
                 std::string fn, std::string base_fn,
                 std::unordered_map<std::string, int> &seen,
                 ExprAST *expr,
                 std::vector<int> &owned_ids,
                 int &own_ret_count, int &new_ret,
                 std::unordered_map<int, int> &ownid_to_size) {

    if (auto *callexpr = dynamic_cast<NameableCall*>(expr)) {
        std::string callee = callexpr->Callee;
        std::string basecallee = callexpr->BaseCallee;
        EscapeAnalysis(basecallee, callee, seen);
        // if(begins_with(callee, "ResNet")) {
        //     std::cout << "\nEscapeAnalysis " << fn << ": " << callee << "\n";
        //     std::cout << "function_own_ret_count " << (function_own_ret_count.count(callee)) << "\n";
        // }

        // if(begins_with(fn, "train")) {
        //     std::cout << "start " << fn << " | " << callee << " \n";
        // }
        if (!function_own_ret_count.count(callee))
            return;
        // if(begins_with(fn, "train")) {
        //     std::cout << "proceed " << fn << " | " << callee << " \n";
        // }

        if (!function_own_ret_count.count(callee))
            LogError(-1, "Can't set return count for " + callee);
        ownid_to_size[callexpr->OwnedId] = function_own_ret_count[callee];

        bool caller_transfers = fn_borrows[base_fn].count(callexpr->MemId)>0;

        int memid = callexpr->GetMemId()[0];
        std::vector<std::tuple<int,int,std::string>> partialtakes;

        bool fn_transfers=false, is_incomplete_transfer=false;
        for(auto &retid : function_escapes[callee]) {
            int ret_memid = fn_escape_to_memid[callee][retid];


            if (fn_borrows[basecallee].count(ret_memid)>0) {
                fn_transfers=true;
                is_incomplete_transfer = in_vec(ret_memid,
                                    fn_borrows_incomplete[basecallee]);
                partialtakes.push_back({memid, ret_memid, "__skip__"});
                // std::cout << "\n\t\033[33mcallee ret partial " << basecallee << " | " << ret_memid << " (transfer to:) " << (fn_borrows[basecallee][ret_memid][0]&MASK_16) << "\033[0m\n\n";
                break;
            }
        }

        if (is_incomplete_transfer) {
            // std::cout << "\n\t\033[33mhas partial: " << fn << "|" << callee << "\033[0m\n\n";
            fn_borrows[base_fn][memid].push_back(memid);
            fn_borrows_incomplete[base_fn].push_back(memid);
        }
        callexpr->partialtakes = partialtakes;

        if (caller_transfers||fn_transfers)
            SetToBorrowedRet(parser_struct, callexpr, partialtakes);

        return;
    }

    if (auto *binop = dynamic_cast<BinaryExprAST*>(expr)) {
        if (!binop->IsCall)
            return;

        std::string callee = binop->Operation;
        std::string basecallee = binop->BaseOperation;
        EscapeAnalysis(basecallee, callee, seen);

        if (!function_own_ret_count.count(callee))
            return;



        if (!function_own_ret_count.count(callee))
            LogError(-1, "Can't set return count for " + callee);
        ownid_to_size[binop->OwnedId] = function_own_ret_count[callee];

        int memid = binop->GetMemId()[0];

        bool caller_transfers = fn_borrows[base_fn].count(memid)>0;

        std::vector<std::tuple<int,int,std::string>> partialtakes;

        bool fn_transfers=false, is_incomplete_transfer=false;
        for(auto &retid : function_escapes[callee]) {
            int ret_memid = fn_escape_to_memid[callee][retid];

            if (fn_borrows[basecallee].count(ret_memid)>0) {
                fn_transfers=true;
                is_incomplete_transfer = in_vec(ret_memid,
                                    fn_borrows_incomplete[basecallee]);
                // std::cout << "\n\t\033[33mbinop ret partial " << basecallee << " | " << memid << "\033[0m\n\n";
                partialtakes.push_back({memid, ret_memid, "__skip__"});
                break;
            }
        }

        if (is_incomplete_transfer) {
            // std::cout << "\n\t\033[31mESCAPE: " << base_fn << " -- " << callee << ", owned: " << binop->OwnedId << ", memid: " << memid << "\033[0m\n\n";
            fn_borrows[base_fn][memid].push_back(memid);
            fn_borrows_incomplete[base_fn].push_back(memid);
        }

        if (caller_transfers||fn_transfers)
            SetToBorrowedRet(parser_struct, binop, partialtakes);


        return;
    }



    // Ret
    if (auto *ret_expr = dynamic_cast<RetExprAST*>(expr)) {
        for (auto &var : ret_expr->Vars) {
            int owned_id = var->GetIsOwned();
            // todo: can change to >=0?
            if (owned_id!=OM_non_obj) {
                fn_escape_to_memid[fn][owned_id] = var->GetMemId()[0];
                owned_ids.push_back(owned_id);
                if(ownid_to_size.count(owned_id)) {
                    own_ret_count+=ownid_to_size[owned_id];
                }
                else
                    own_ret_count++;
            }
            else if (auto *callexpr = dynamic_cast<NameableCall*>(var.get()))
                continue;
            else if (auto *callexpr = dynamic_cast<BinaryExprAST*>(var.get())) {
                if (callexpr->IsCall)
                    continue;
                else
                    new_ret++;
            }
            else
                new_ret++;
            if (owned_ids.size()>0&&ret_expr->Vars.size()>1)
                LogErrorC(-1, "Tuple function return does not yet support owned values.");
        }
    }
}


void EscapeAnalysis(std::string base_callee, std::string fn_name,
                    std::unordered_map<std::string, int> &seen) {
    if (in_vec(base_callee, native_fn)
        ||seen.count(fn_name)>0
        ||!TheJIT->fn_map.count(base_callee))
        return;

    seen[fn_name] = 1;
    FunctionAST *fn_ast = TheJIT->fn_map[base_callee];
    std::vector<std::unique_ptr<ExprAST>> &Body = fn_ast->Body;
    Parser_Struct *parser_struct = fn_ast->parser_struct;
    parser_struct->sfn(fn_name);
    parser_struct->self_obj_owned = fn_with_owned_self.count(fn_name);

    std::vector<int> owned_ids;
    std::unordered_map<int, int> ownid_to_size;
    int new_ret=0, own_ret_count=0;

    for (auto &body : Body) {
      body->TraversePost([parser_struct, &fn_name, &base_callee,
              &seen, &owned_ids,
              &own_ret_count, &new_ret,
              &ownid_to_size](ExprAST *node) {
        GetOwnedRet(parser_struct, fn_name, base_callee,
                    seen, node,
                    owned_ids,
                    own_ret_count, new_ret,
                    ownid_to_size);
      });
    }

    if (own_ret_count>0&&new_ret>0) {
        LogError(parser_struct->line, "Ambiguous return for \"" + fn_name + "\". Cannot return GC arena and owned pointers from the same function.");
    }

    
    if (own_ret_count==0)
        return;

    function_escapes[fn_name] = owned_ids;
    function_own_ret_count[fn_name] = own_ret_count;
}

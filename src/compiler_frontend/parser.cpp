#include "parser.h"
#include "llvm/IR/Value.h"


#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <execinfo.h>
#include <execution>
#include <iostream>
#include <map>
#include <memory>
#include <random>
#include <stdio.h>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>



#include "../../lsp/json.hpp"
// #include "../codegen/string.h"
#include "../common/include.h"
#include "../runtime/data_types/data_tree.h"
#include "expressions.h"
#include "include.h"
#include "logging.h"
#include "modules.h"
#include "tokenizer.h"




Arg_Pair::Arg_Pair(Data_Tree dt, std::string name, std::unique_ptr<Nameable> expr) : dt(dt), name(name), expr(std::move(expr)) {}

Arg_Pair::Arg_Pair(Data_Tree dt, std::string name) : dt(dt), name(name) {}




void print_caller() {
    void* buffer[10];
    int nptrs = backtrace(buffer, 10);
    char** symbols = backtrace_symbols(buffer, nptrs);

    if (nptrs >= 3)
        std::cout << "Previous function: " << symbols[2] << '\n';
    else
        std::cout << "No previous function found.\n";

    free(symbols);
}




std::map<std::string, std::map<std::string, Data_Tree>> Object_toClass;
std::map<std::string, std::vector<std::string>> ClassNativeMethods;
std::map<std::string, std::map<std::string, std::shared_ptr<ExprAST>>> ArgsInit;
std::map<std::string, std::map<std::string, int>> ChannelDirections;


int has_previous_async=0;

std::vector<std::unique_ptr<ExprAST>> asyncs_body;

using namespace llvm;




std::map<std::string, std::map<std::string, Data_Tree>> data_typeVars;
std::map<std::string, std::map<std::string, std::string>> typeVars;

std::map<std::string, std::map<std::string, int>> ClassVariables;
std::map<std::string, std::map<std::string, int>> ClassAttrs;
std::map<std::string, std::vector<std::string>> ClassAttrsName;
std::unordered_map<std::string, int> ClassSize;
std::map<std::string, llvm::Type *> ClassStructs;


size_t HashArgs(std::string &Callee, std::vector<std::unique_ptr<ExprAST>> &Args) {
    size_t hash = 0;
    for (auto &arg : Args) {
        Data_Tree dt = arg->GetDataTree();
        hash+=dt.Hash();
    }
    return hash;
}


Fnname::Fnname(std::string fn) : fn(fn) {}

Parser_Struct::Parser_Struct() {}

Parser_Struct::Parser_Struct(std::string fn) : base_name(fn) {
    this->fnname = new Fnname(fn);
}

Parser_Struct *Parser_Struct::Copy() {
  Parser_Struct *copy = new Parser_Struct();
  copy->fnname = fnname;
  copy->class_name = class_name;
  copy->base_name = base_name;
  copy->prev_function_name = prev_function_name;
  copy->parse_fn = parse_fn;
  copy->can_be_string=can_be_string;
  copy->can_be_list=can_be_list;
  copy->has_compiled_args=has_compiled_args;
  copy->gpu=gpu;
  copy->line=line;
  copy->owned_id=owned_id;
  copy->mem_id=mem_id;
  copy->scope_depth=scope_depth;
  copy->control_flow_depth=control_flow_depth;
  copy->cvalues=cvalues;
  copy->branch_id = branch_id;
  copy->control_stmt_id = control_stmt_id;
  return copy;
};

// Compiled args
CompiledArgs::CompiledArgs(Data_Tree dt, std::string name, std::unique_ptr<ExprAST> expr) : dt(dt), name(name), expr(std::move(expr)) {}
std::unordered_map<std::string,std::vector<std::unique_ptr<CompiledArgs>>> Fn_Compiled_Args;
std::unordered_map<std::string,std::unordered_map<FnCompiledValues, int, CompValHasher, CompValEqual>> Fn_Compiled_Version;
std::unordered_map<std::string,int> Fn_Last_Version;
std::unordered_map<std::string,FnCompiledValues> Fn_Compiled_Values;


std::string Extract_List_Suffix(const std::string& input) {
    std::string target = "_list";
    size_t pos = input.find(target);
    if (pos != std::string::npos) {
        // Find the beginning of "list"
        size_t list_start = input.find("list", pos);
        if (list_start != std::string::npos) {
            return input.substr(list_start);
        }
    }


    target = "_dict";
    pos = input.find(target);
    if (pos != std::string::npos) {
        // Find the beginning of "list"
        size_t list_start = input.find("dict", pos);
        if (list_start != std::string::npos) {
            return input.substr(list_start);
        }
    }

    return input; // Return original string if "_list" not found
}


std::string Extract_List_Prefix(const std::string& input) {
    std::string target = "_list";
    size_t pos = input.find(target);
    if (pos != std::string::npos)
        return input.substr(0, pos);

    target = "_dict";
    pos = input.find(target);
    if (pos != std::string::npos)
        return input.substr(0, pos);

    target = "_vec";
    pos = input.find(target);
    if (pos != std::string::npos)
        return input.substr(0, pos);


    return input; // Return original string if "_list" not found
}


Data_Tree Parse_Data_Type(std::string root_type, Parser_Struct *parser_struct, bool is_generic=false) {

  Data_Tree data_type = Data_Tree(root_type);

  // std::cout << "data " << root_type << ": " << parser_struct->line << "\n";
  if (CurTok=='[') {
      getNextToken(); // eat [
      int dims=0;
      while(CurTok!=']') {
          std::string num;
          if(CurTok==tok_int)
            num = std::to_string((int)NumVal);
          else {
            if (parser_struct->cvalues.ints.count(IdentifierStr)==0) {
                LogErrorBreakLine(parser_struct->line, root_type + "[]' a number. Got " + ReverseToken(CurTok));
                return data_type;
            }
            num = parser_struct->cvalues.ints[IdentifierStr];
            std::cout << "---------GET NUM " << num << "\n";
          }
          getNextToken(); // eat num_val
          dims++;
          data_type.Nested_Data.push_back(num);
          if (CurTok==']')
            break;
          if (CurTok!=',')
            LogErrorBreakLine(parser_struct->line, root_type + "[] expected \",\" or \"]\". Got " + ReverseToken(CurTok));
          getNextToken(); // eat ,
      }
      getNextToken(); // eat ]
      if (dims>0)
          data_type.is_array=true;
      else
          data_type.is_buffer=true;
      return data_type;
  }

  // std::cout << " 2" << "\n";
  getNextToken(); // eat <  
  while(CurTok!='>') {
    std::string dt = IdentifierStr;
    if(CurTok==tok_int) {
        CurTok = tok_data;
        dt = std::to_string((int)NumVal);
    }

    bool is_generic_type=false;
    if(CurTok!=tok_data&&CurTok!=tok_struct\
            &&Classes.count(dt)==0&&root_type!="layout") {
      if (is_generic)
          is_generic_type=true;
      else {
          LogErrorBreakLine(parser_struct->line, root_type + " requires a data type, got: " + ReverseToken(CurTok));
          return data_type;
      }
    }

    getNextToken(); // eat identifier

      // std::cout << " 3 " << dt << "\n";
    Data_Tree nested_dt;
    
    if(CurTok=='<'||CurTok=='[') {
        // std::cout << "parse nested " << "\n";
        nested_dt = Parse_Data_Type(dt, parser_struct);
    }
    else if (IdentifierStr=="smem") {
        // std::cout << "parse smem " << "\n";
      data_type.is_smem=true;
      nested_dt = Data_Tree(dt);
    } else {
      if (root_type=="layout") {
          // std::cout << "as layout " << parser_struct << "\n";
          // std::cout << "as layout " << IdentifierStr << "\n";
          // std::cout << "as layout " << parser_struct->base_name << "\n";
          // std::cout << "as layout " << parser_struct->fn() << "\n";
          // std::cout << "ADD INT " << parser_struct->fn() << " " << IdentifierStr << "\n";
          data_typeVars[parser_struct->fn()][IdentifierStr] = Data_Tree("int");
      }
      nested_dt = Data_Tree(dt);
    }
    
    nested_dt.is_generic = is_generic_type;
    data_type.Nested_Data.push_back(nested_dt);

    if(CurTok==',')
      getNextToken();
  }

  getNextToken(); // eat >


  return data_type;
}

Data_Tree ParseDataTree(std::string data_type, bool is_struct, Parser_Struct *parser_struct) {
  
  getNextToken(); // eat data token. 
  Data_Tree data_tree;

  
  if (CurTok=='<'||CurTok=='[')
    data_tree = Parse_Data_Type(data_type, parser_struct);
  else
    data_tree = Data_Tree(data_type);
  return data_tree;
}

Data_Tree ParseDataTree(std::string &data_type, bool &is_struct, Parser_Struct *parser_struct, bool &is_owned, bool &is_view) {

    if (CurTok==tok_view) {
        is_view=true;
        is_owned=true;
        getNextToken();
    }
    if (CurTok==tok_owned) {
        is_owned=true;
        getNextToken();
    }
    is_struct=is_struct||(CurTok==tok_struct);
    data_type = IdentifierStr; 
    Data_Tree ret_dt = ParseDataTree(data_type, is_struct, parser_struct);
    ret_dt.is_view = is_view;
    return ret_dt;
}


/// numberexpr ::= number
std::unique_ptr<ExprAST> ParseNumberExpr(Parser_Struct *parser_struct,
                                    bool is_double_dot, bool is_inf) {
  auto Result = std::make_unique<NumberExprAST>(NumVal);
  Result->SetIsInf(is_inf);
  if (is_double_dot)
      CurTok = tok_double_dot;
  else
      getNextToken(); // consume the number
  return std::move(Result);
}

std::unique_ptr<ExprAST> ParseIntExpr(Parser_Struct *parser_struct,
                                    bool is_double_dot, bool is_inf) {
  auto Result = std::make_unique<IntExprAST>(IntVal);
  Result->SetIsInf(is_inf);
  if (is_double_dot)
      CurTok = tok_double_dot;
  else
      getNextToken(); // consume the number
  return std::move(Result);
}


std::unique_ptr<ExprAST> ParseConstExpr(Parser_Struct *parser_struct, std::string class_name) { 
  auto Result = std::make_unique<ConstExprAST>(parser_struct, IdentifierStr);
  getNextToken(); // consume the const
  return std::move(Result);
}

std::unique_ptr<ExprAST> ParseHexaExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<IntExprAST>((int)HexaVal);
  getNextToken(); // consume the number
  return std::move(Result);
}

std::unique_ptr<ExprAST> ParseLutLoExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<LutLoExprAST>();
  getNextToken(); // consume the number
  return std::move(Result);
}
std::unique_ptr<ExprAST> ParseLutHiExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<LutHiExprAST>();
  getNextToken(); // consume the number
  return std::move(Result);
}


std::unique_ptr<ExprAST> ParseBoolExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<BoolExprAST>(BoolVal);
  getNextToken(); // consume the bool
  return std::move(Result);
}


std::unique_ptr<ExprAST> ParseStringExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<StringExprAST>(parser_struct,IdentifierStr);
  getNextToken(); // consume the "
  return std::move(Result);
}

std::unique_ptr<ExprAST> ParseCharExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<CharExprAST>(NumVal);
  getNextToken(); // consume the '
  return std::move(Result);
}
std::unique_ptr<ExprAST> ParseNilExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<NullPtrExprAST>();
  getNextToken(); // consume the '
  return std::move(Result);
}

std::unique_ptr<ExprAST> ParseBreakExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<BreakExprAST>();
  getNextToken(); // eat break
  return std::move(Result);
}
std::unique_ptr<ExprAST> ParseContinueExpr(Parser_Struct *parser_struct) {
  auto Result = std::make_unique<ContinueExprAST>();
  getNextToken(); // eat continue
  return std::move(Result);
}


inline void handle_tok_space() {
  while(CurTok==tok_space)
    getNextToken();
}


std::unique_ptr<ExprAST> ParseNameableExpr(Parser_Struct *parser_struct,
        std::unique_ptr<Nameable> inner, std::string class_name,
        bool can_be_list, int depth) {
  depth++;
    
  bool is_unique = CurTok=='$';
  bool is_owned_unique = CurTok=='&';
  // bool is_unique = CurTok=='&'||CurTok=='$';
  // bool is_owned_unique=false;
  if (is_owned_unique||is_unique)
        getNextToken();
    
  std::string IdName = IdentifierStr;
  getNextToken(); // eat identifier.

  std::unique_ptr<Nameable> nameable = std::make_unique<Nameable>(parser_struct,
                                                IdName, depth, is_unique, is_owned_unique);
  nameable->AddNested(std::move(inner));
  

 
  // if (CurTok==tok_identifier)
  //     return LogErrorBreakLine(parser_struct->line, "Could not associate expression to word: " + IdName);

  if (CurTok==',' && can_be_list && depth==1) {
    std::vector<std::unique_ptr<Nameable>> IdentifierList;

    IdentifierList.push_back(std::move(nameable));
    while(CurTok==',') {
      getNextToken(); // get comma
      getNextToken(); // get identifier

      nameable = std::make_unique<Nameable>(parser_struct, IdentifierStr, depth);
      IdentifierList.push_back(std::move(nameable));
    } 
    
    return std::move(std::make_unique<VariableListExprAST>(std::move(IdentifierList)));
  } 


  
  
  if(in_vec(IdName,LLVM_IR_Functions) && CurTok=='(' && depth==1)
    return ParseLLVM_IR_CallExpr(parser_struct, std::move(nameable), class_name);

  if (CurTok=='.') {
    getNextToken();
    return ParseNameableExpr(parser_struct, std::move(nameable), class_name, can_be_list, depth);
  }
  if (CurTok=='(')
    return ParseCallExpr(parser_struct, std::move(nameable), class_name, depth);

  if (CurTok=='['||CurTok=='{')
    return ParseIdxExpr(parser_struct, std::move(nameable), class_name, depth);

  
  // std::cout << "DEPTH " << depth << "\n";
  // if (depth==1)

  // nameable->GetDataTree();
  
  std::unique_ptr<ExprAST> expr_ptr(static_cast<ExprAST*>(nameable.release()));
  return std::move(expr_ptr);
}

/// parenexpr ::= '(' expression ')'
std::unique_ptr<ExprAST> ParseParenExpr(Parser_Struct *parser_struct, std::string class_name) {

  
  getNextToken(); // eat (.

  auto V = ParseExpression(parser_struct, class_name);
  if (!V)
    return nullptr;

  if (CurTok != ')')
    return LogError(parser_struct->line, "Expected ')' on parenthesis expression.");
  

  getNextToken(); // eat ).
  return V;
}


std::unique_ptr<ExprAST> ParseChannelExpr(Parser_Struct *parser_struct, std::string class_name) {
  Data_Tree data_tree = ParseDataTree("channel", true, parser_struct);
  

  if(CurTok!=tok_identifier)
    LogError(parser_struct->line, "Unexpected token " + ReverseToken(CurTok) + ". Expected channel name.");

  std::string IdName = IdentifierStr;

  getNextToken(); // eat identifier



  data_typeVars[parser_struct->fn()][IdName] = data_tree;
  ChannelDirections[parser_struct->fn()][IdName] = ch_both;

  return std::make_unique<ChannelExprAST>(parser_struct, data_tree, IdName);
}


std::unique_ptr<ExprAST> ParseObjectInstantiationExpr(Parser_Struct *parser_struct, std::string class_name) {



  std::string _class = IdentifierStr;

  getNextToken(); // eat class name

  
  bool is_self=false;
  bool is_attr=false;
  std::string pre_dot;
  std::unique_ptr<ExprAST> VecInitSize = nullptr;
      


  if (CurTok==tok_self)
  {
    getNextToken();
    is_self=true;
  }


  std::string Name;
  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
  std::vector<std::vector<std::unique_ptr<ExprAST>>> Args;
  std::vector<bool> has_init;
  while (true) {

    Name = IdentifierStr;
    typeVars[parser_struct->fn()][Name] = _class;



    if (!is_self)
      Object_toClass[parser_struct->fn()][IdentifierStr] = Data_Tree(_class);


    getNextToken(); // eat identifier.

        
    std::unique_ptr<ExprAST> Init = nullptr;  
    


    
    if(CurTok=='=')
    {
      getNextToken(); // eat =
      Init = ParseExpression(parser_struct, class_name, false);
    }
    
    if(CurTok=='(') {
      has_init.push_back(true);
      auto args = Parse_Arguments(parser_struct, class_name);
      if (!args)
        return nullptr;
      Args.push_back(std::move(*args));
    }
    else {
      has_init.push_back(false);
      Args.push_back({});
    }

    VarNames.push_back(std::make_pair(Name, std::move(Init)));

    // End of var list, exit loop.
    if (CurTok != ',')
      break;
    getNextToken(); // eat the ','.

    if (CurTok != tok_identifier)
      return LogError(parser_struct->line, "Expected object identifier names.");
  }



  auto aux = std::make_unique<ObjectExprAST>(parser_struct, std::move(VarNames), std::move(has_init), std::move(Args), "object", std::move(VecInitSize), _class);
  aux->SetSelf(is_self);
  aux->SetIsAttribute(is_attr);


  return aux;
}


std::unique_ptr<IndexExprAST> ParseIdx(Parser_Struct *parser_struct, std::string class_name, char closing_tok) {
  
  std::vector<DimSlice> slices;
  while (true) {
      std::unique_ptr<ExprAST> idx, second_idx=nullptr;
      bool is_slice = false;

      if (CurTok==':') { // [:-1]
        is_slice = true;
        getNextToken(); // :

        idx = std::make_unique<IntExprAST>(0);
        if (!(CurTok==','||CurTok==']'))
          second_idx = ParseExpression(parser_struct, class_name, false);
      } else { 

        idx = ParseExpression(parser_struct, class_name, false);

        if (CurTok==':') {
          is_slice = true;
          getNextToken(); // :

          if (!(CurTok==','||CurTok==closing_tok))
            second_idx = ParseExpression(parser_struct, class_name, false);
        }
      }
      slices.push_back({std::move(idx), std::move(second_idx), is_slice});
      if (CurTok!=',')
          break;
      getNextToken();
  }


  return std::make_unique<IndexExprAST>(std::move(slices));
}



std::unique_ptr<ExprAST> ParseIdentifierListExpr(Parser_Struct *parser_struct, std::string class_name, std::vector<std::tuple<std::string, int, std::vector<std::unique_ptr<ExprAST>>>> Names) {

  std::string type;
  std::vector<std::string> types;
  std::string IdName = IdentifierStr;


  

  
  if (typeVars[parser_struct->fn()].find(IdName) != typeVars[parser_struct->fn()].end())
    type = typeVars[parser_struct->fn()][IdName];

  types.push_back(type);

  Names.clear();

  

  while(CurTok==',')
  {
    getNextToken();


    

    IdName = IdentifierStr;
    std::cout << "NEW IDNAME " << IdName << ".\n";

    getNextToken();
  }

}




void PrintNameable(const std::unique_ptr<Nameable> &name) {

  std::vector<Nameable*> names;


  const Nameable* curr = name.get();
  while(name->Inner!=nullptr)
  {
    names.push_back(const_cast<Nameable*>(curr));
    curr = curr->Inner.get();
  }
  for(auto &n : names)
    std::cout << n->Name << ".";
  std::cout << "\n";
}



std::unique_ptr<ExprAST> ParseLLVM_IR_CallExpr(Parser_Struct *parser_struct, std::unique_ptr<Nameable> inner, std::string class_name) {
  auto Args = Parse_Arguments(parser_struct, class_name);
  if (!Args)
    return nullptr;

  std::unique_ptr<NameableLLVMIRCall> call_expr = std::make_unique<NameableLLVMIRCall>(parser_struct, std::move(inner), std::move(*Args));

  // if (CurTok=='.')
  // {
  //   std::cout << "call expr parsing to nameable" << ".\n";
  //   getNextToken();
  //   return ParseNameableExpr(parser_struct, std::move(call_expr), class_name, false, depth);
  // }

  std::unique_ptr<ExprAST> expr_ptr(static_cast<ExprAST*>(call_expr.release()));
  return std::move(expr_ptr);
}





std::unique_ptr<ExprAST> ParseIdxExpr(Parser_Struct *parser_struct, std::unique_ptr<Nameable> inner, std::string class_name, int depth) {
  bool is_bracket = CurTok=='{';
  char closing_tok = (is_bracket) ? '}' : ']';
  getNextToken(); // eat [ | {
  std::unique_ptr<IndexExprAST> index_expr = ParseIdx(parser_struct, class_name, closing_tok);
  if(CurTok!=closing_tok)
    LogError(parser_struct->line, "Expected " + closing_tok);
  getNextToken(); // eat ]


  std::unique_ptr<NameableIdx> vec_expr = std::make_unique<NameableIdx>(parser_struct,
                                std::move(inner), std::move(index_expr), is_bracket);


  if (CurTok=='(')
    return ParseCallExpr(parser_struct, std::move(vec_expr), class_name, depth);
  if (CurTok=='['||CurTok=='{')
    return ParseIdxExpr(parser_struct, std::move(vec_expr), class_name, depth);
  if (CurTok=='.') {
    getNextToken();
    return ParseNameableExpr(parser_struct, std::move(vec_expr), class_name, false, depth);
  }
  

  std::unique_ptr<ExprAST> expr_ptr(static_cast<ExprAST*>(vec_expr.release()));
  return std::move(expr_ptr);
}


CallArgsTy Parse_Compile_Args(Parser_Struct *parser_struct, std::string class_name) {
    CallArgsTy compiled_args = CallArgsTy();
    if (CurTok=='<') {
        getNextToken(); // eat <
        int i=0;
        while(true) {
            if (CurTok==tok_int)
                compiled_args.ints.push_back(IntVal);
            if (CurTok==tok_identifier)
                compiled_args.strings.push_back(IdentifierStr);
            if (CurTok==tok_number)
                compiled_args.floats.push_back(NumVal);
            getNextToken();
            if(CurTok=='>')
                break;
            if(CurTok!=',')
                LogErrorC(parser_struct->line, "Compile-time args expected , or ]");
            getNextToken(); // eat ,
        }
        getNextToken(); // eat >
    }
    return compiled_args;
}



std::unique_ptr<ExprAST> ParseCallExpr(Parser_Struct *parser_struct, std::unique_ptr<Nameable> inner, std::string class_name, int depth) {

  std::string prev_call_fn = parser_struct->parse_fn;
  parser_struct->parse_fn = IdentifierStr;
  auto Args = Parse_Arguments(parser_struct, class_name);
  if (!Args)
    return nullptr;
  parser_struct->parse_fn = prev_call_fn;

  // auto CompiledArgs = Parse_Compile_Args(parser_struct, class_name);
  CallArgsTy CompiledArgs = CallArgsTy();

  std::unique_ptr<NameableCall> call_expr = std::make_unique<NameableCall>(parser_struct, std::move(inner), std::move(*Args), CompiledArgs);

  if (CurTok=='.') {
    getNextToken();
    return ParseNameableExpr(parser_struct, std::move(call_expr), class_name, false, depth);
  }
  if (CurTok=='['||CurTok=='{')
    return ParseIdxExpr(parser_struct, std::move(call_expr), class_name, depth);

  std::unique_ptr<ExprAST> expr_ptr(static_cast<ExprAST*>(call_expr.release()));
  return std::move(expr_ptr);
}













/// ifexpr ::= 'if' expression 'then' expression 'else' expression
std::unique_ptr<ExprAST> ParseIfExpr(Parser_Struct *parser_struct, std::string class_name)
{
  
  int cur_level_tabs = SeenTabs;

  getNextToken(); // eat the if.

  
  //std::cout << "If tabs level: " << cur_level_tabs <<  "\n";
  

  // condition.
  auto Cond = ParseExpression(parser_struct, class_name);

  if (!Cond) {
    std::cout << "cond is null" << ".\n";
    return nullptr;
  }


  if(CurTok==tok_space)
    getNextToken();

  
  uint64_t branch_id = parser_struct->branch_id++;
  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;

  std::vector<std::unique_ptr<ExprAST>> Then, Else;
  // auto prev_vars = data_typeVars[parser_struct->fn()];
  while(true) {
    if (SeenTabs <= cur_level_tabs && CurTok != tok_space)
      break;

    while (CurTok == tok_space)
      getNextToken();
    
    if (SeenTabs <= cur_level_tabs)
      break;
    
    auto body = ParseExpression(parser_struct, class_name);
    if (!body)
      return nullptr;
    Then.push_back(std::move(body));
  }
  
  if (Then.size()==0) {
    LogError(parser_struct->line, "Then is null");
    return nullptr;
  }
  // data_typeVars[parser_struct->fn()] = prev_vars;
  
  
  if(CurTok == tok_space)
    getNextToken();

  //std::cout << "\n\nIf else token: " << ReverseToken(CurTok) <<  "\n\n\n";

  if (CurTok != tok_else) {
    // Else.push_back(std::make_unique<IntExprAST>(0));
    parser_struct->scope_depth--;

    return std::make_unique<IfExprAST>(parser_struct, std::move(Cond),
                                      std::move(Then),
                                      std::move(Else),
                                      scope_depth, cstmtid, branch_id);
  }
  else {
    // prev_vars = data_typeVars[parser_struct->fn()];
    getNextToken(); //eat else
    if(CurTok != tok_space)
      LogError(parser_struct->line, "else requires a line break");
    getNextToken();

    while(true) {

      if (SeenTabs <= cur_level_tabs && CurTok != tok_space)
        break;

      while (CurTok == tok_space)
        getNextToken();

      if (SeenTabs <= cur_level_tabs)
        break;
      
      auto body = ParseExpression(parser_struct, class_name);
      if (!body)
        return nullptr;
      Else.push_back(std::move(body));
    }
    // data_typeVars[parser_struct->fn()] = prev_vars;

  
    if (CurTok==tok_space)
      getNextToken();

    parser_struct->scope_depth--;


    return std::make_unique<IfExprAST>(parser_struct, std::move(Cond),
                                      std::move(Then),
                                      std::move(Else),
                                      scope_depth, cstmtid, branch_id);
  }
}




std::vector<std::unique_ptr<ExprAST>> ParseIndentedBodies(Parser_Struct *parser_struct, int cur_level_tabs, std::string class_name)
{
  std::vector<std::unique_ptr<ExprAST>> Body, NullBody;
  //std::cout << "\nSeen tabs on for body POST: " << SeenTabs << "\n\n";


  bool has_safe_point=false;
  handle_tok_space();
  while(!in_char(CurTok, terminal_tokens)) {
    //std::cout << "\n\nParsing new expression with tabs: " << SeenTabs << " tok: " << ReverseToken(CurTok) << "\n";
    if (SeenTabs <= cur_level_tabs && CurTok != tok_space) {
      //std::cout << "Breaking for with cur tok: " << ReverseToken(CurTok) << " Seen Tabs:" << SeenTabs <<  "\n";
      break;
    } 
    //std::cout << "\nSeen tabs on for body: " << SeenTabs << "\nCur tok: " << ReverseToken(CurTok) << "\n\n";


    //std::cout << "Post space has " << SeenTabs << " tabs.\n";
    if (SeenTabs <= cur_level_tabs)
      break;


    auto body = ParseExpression(parser_struct, class_name);
    if (!body)
      return std::move(NullBody);

    bool has_call = body->GetNeedGCSafePoint();
    if(has_call && !has_safe_point) {
        has_safe_point=true;
        Body.push_back(std::make_unique<GCSafePointExprAST>(parser_struct));
    }

    Body.push_back(std::move(body));
    
    handle_tok_space();
  }

  handle_tok_space();
    
  return std::move(Body);
}





std::unique_ptr<ExprAST> ParseStandardForExpr(Parser_Struct *parser_struct, std::string class_name, int cur_level_tabs, std::string IdName) {
  getNextToken(); // eat '='.

  auto Start = ParseExpression(parser_struct, class_name, false);
  if (!Start)
    return nullptr;
  if (CurTok != ',')
    return LogError(parser_struct->line, "Expected ',' after for's control variable initial value.");
  getNextToken();

  
  


  auto End = ParseExpression(parser_struct, class_name);
  if (!End)
    return nullptr;



  std::unique_ptr<ExprAST> Step = std::make_unique<IntExprAST>(1.0);
  if (CurTok == ',') { // The step value is optional.
    getNextToken();
    auto aux = ParseExpression(parser_struct, class_name);
    if (aux)
      Step = std::move(aux);
  }
  
  std::vector<std::unique_ptr<ExprAST>> Body;


  // auto prev_vars = data_typeVars[parser_struct->fn()];
  Parser_Struct *loop_parser_struct = parser_struct->Copy();
  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;
  Body = ParseIndentedBodies(loop_parser_struct, cur_level_tabs, class_name);
  // data_typeVars[parser_struct->fn()] = prev_vars;

  return std::make_unique<ForExprAST>(IdName, std::move(Start),
                                       std::move(End),
                                       std::move(Step),
                                       std::move(Body), parser_struct,
                                       scope_depth, cstmtid);
}


std::unique_ptr<ExprAST> ParseForInExpr(Parser_Struct *parser_struct, std::string class_name, int cur_level_tabs, std::string IdName) {

  
  getNextToken(); // eat "in".


  auto Vec = ParseExpression(parser_struct, class_name);
  if (!Vec)
    return nullptr;
  


  std::vector<std::unique_ptr<ExprAST>> Body;
  Parser_Struct *loop_parser_struct = parser_struct->Copy();
  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;
  Body = ParseIndentedBodies(loop_parser_struct, cur_level_tabs, class_name);


  return std::make_unique<ForInExprAST>(IdName, std::move(Vec), std::move(Body), parser_struct,
          scope_depth, cstmtid);
}


std::unique_ptr<ExprAST> ParseForEachExpr(Parser_Struct *parser_struct, std::string class_name, int cur_level_tabs) {

  
  getNextToken(); // eat "each"


  if (CurTok!=tok_data&&CurTok!=tok_identifier)
    LogError(parser_struct->line, "for each expected a data type");
  
  std::string data_type = IdentifierStr;
  getNextToken(); // eat data type
  

  if (CurTok!=tok_in)
    LogError(parser_struct->line, "for each expected \"in\"");
  getNextToken(); // eat "in"


  auto obj = ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, false);


  if (CurTok!=tok_as)
    LogError(parser_struct->line, "for each expected \"as\"");
  getNextToken(); // eat "as"

  if (CurTok!=tok_identifier)
    LogError(parser_struct->line, "for each expected a loop var name");
  std::string varname = IdentifierStr;
  getNextToken(); // eat loop var


  if (CurTok!=tok_space)
    LogError(parser_struct->line, "for each expected line break");
  getNextToken(); // eat \n



  std::vector<std::unique_ptr<ExprAST>> Body;
  Parser_Struct *loop_parser_struct = parser_struct->Copy();
  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;
  Body = ParseIndentedBodies(loop_parser_struct, cur_level_tabs, class_name);


  return std::make_unique<ForEachExprAST>(data_type, varname,
          std::move(obj), std::move(Body), parser_struct,
          scope_depth, cstmtid);
}



/// forexpr ::= 'for' identifier '=' expr ',' expr (',' expr)? 'in' expression
std::unique_ptr<ExprAST> ParseForExpr(Parser_Struct *parser_struct, std::string class_name) {

  int cur_level_tabs = SeenTabs;

  //std::cout << "\nSeen tabs on for: " << SeenTabs << "\n\n";

  getNextToken(); // eat the for.

  if (CurTok==tok_each)
    return ParseForEachExpr(parser_struct, class_name, cur_level_tabs);

  if(CurTok!=tok_identifier)
    LogError(parser_struct->line, "Unexpected token \"" + ReverseToken(CurTok) + "\" on \"for in\" expression. Expected control variable name.");
 



  std::string IdName = IdentifierStr;
  getNextToken(); // eat identifier.  



  if (CurTok==tok_in)
    return ParseForInExpr(parser_struct, class_name, cur_level_tabs, IdName);

  

  if (CurTok=='=') {
    typeVars[parser_struct->fn()][IdName] = "int";
    data_typeVars[parser_struct->fn()][IdName] = Data_Tree("int");
    return ParseStandardForExpr(parser_struct, class_name, cur_level_tabs, IdName);
  }
  else
    return LogError(parser_struct->line, "Expected for's control variable initial value.");
}



/// whileexpr ::= 'while' identifier '=' expr ',' expr (',' expr)? 'in' expression
std::unique_ptr<ExprAST> ParseWhileExpr(Parser_Struct *parser_struct, std::string class_name) {

  int cur_level_tabs = SeenTabs;

  getNextToken(); // eat the while.


  //if (CurTok != tok_identifier)
  //  return LogError(parser_struct->line, "Identificador da variável de controle esperado depois do while.");


  auto Cond = ParseExpression(parser_struct, class_name);
  if (!Cond)
    return nullptr;
  
  // auto prev_vars = data_typeVars[parser_struct->fn()];
  Parser_Struct *loop_parser_struct = parser_struct->Copy();
  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;
  std::vector<std::unique_ptr<ExprAST>> Body = ParseIndentedBodies(loop_parser_struct, cur_level_tabs, class_name);
  // data_typeVars[parser_struct->fn()] = prev_vars;

  return std::make_unique<WhileExprAST>(std::move(Cond),
          std::move(Body), parser_struct,
          scope_depth, cstmtid);
}



std::unique_ptr<ExprAST> ParseAsyncExpr(Parser_Struct *parser_struct, std::string class_name) {

  int cur_level_tabs = SeenTabs;

  getNextToken(); // eat async
 
  std::vector<std::unique_ptr<ExprAST>> Bodies;
  
  std::string async_scope = parser_struct->fn() + "_async";


  Parser_Struct *body_parser_struct = parser_struct->Copy(); 
  body_parser_struct->fnname = new Fnname(async_scope);
  body_parser_struct->base_name = async_scope;

  Bodies.push_back(std::make_unique<IncThreadIdExprAST>());
  if (CurTok!=tok_space)
    Bodies.push_back(std::move(ParseExpression(body_parser_struct, class_name)));
  else
    Bodies = ParseIndentedBodies(body_parser_struct, cur_level_tabs, class_name);
  
  
  if(parser_struct->fn()!="__anon_expr")
    has_previous_async++;

  return std::make_unique<AsyncExprAST>(std::move(Bodies), parser_struct);
}


std::unique_ptr<ExprAST> ParseSpawnExpr(Parser_Struct *parser_struct, std::string class_name) {
  int cur_level_tabs = SeenTabs;

  getNextToken(); // eat spawn
  

  std::string async_scope = parser_struct->fn() + "_spawn";


  Parser_Struct *body_parser_struct = parser_struct->Copy();
  body_parser_struct->fnname = new Fnname(async_scope);
  body_parser_struct->base_name = async_scope;

  std::vector<std::unique_ptr<ExprAST>> Bodies;
  Bodies.push_back(std::make_unique<IncThreadIdExprAST>());
  if (CurTok != tok_space)
    Bodies.push_back(std::move(ParseExpression(body_parser_struct, class_name)));
  else
    Bodies = ParseIndentedBodies(body_parser_struct, cur_level_tabs, class_name);
  
  
  if(parser_struct->fn()!="__anon_expr")
    has_previous_async++;
   
  return std::make_unique<SpawnExprAST>(std::move(Bodies), parser_struct);
}

std::unique_ptr<ExprAST> ParseAsyncsExpr(Parser_Struct *parser_struct, std::string class_name) {
  int cur_level_tabs = SeenTabs;

  getNextToken(); // eat the asyncs.

  auto asyncs_count = ParseExpression(parser_struct, class_name);
  

  std::vector<std::unique_ptr<ExprAST>> Bodies;
  
  std::string async_scope = parser_struct->fn() + "_asyncs";

  Parser_Struct *body_parser_struct = parser_struct->Copy();
  body_parser_struct->fnname = new Fnname(async_scope);
  body_parser_struct->base_name = async_scope;
  Bodies.push_back(std::make_unique<IncThreadIdExprAST>());
  if (CurTok != tok_space)
    Bodies.push_back(std::move(ParseExpression(body_parser_struct, class_name)));
  else
    Bodies = ParseIndentedBodies(body_parser_struct, cur_level_tabs, class_name);
  
  
  
  if(parser_struct->fn()!="__anon_expr")
    has_previous_async++;

  return std::make_unique<AsyncsExprAST>(std::move(Bodies), std::move(asyncs_count), parser_struct);
}



std::unique_ptr<ExprAST> ParseFinishExpr(Parser_Struct *parser_struct, std::string class_name) {

  int cur_level_tabs = SeenTabs;
  
  getNextToken(); // eat finish.

  std::vector<std::unique_ptr<ExprAST>> Bodies;
  std::vector<bool> IsAsync;
  

  if (CurTok!=tok_space)
    LogError(parser_struct->line, "Finish requires a line break.");

  getNextToken(); 

  handle_tok_space();

  uint64_t scope_depth = parser_struct->scope_depth++;
  uint64_t cstmtid = (*parser_struct->control_stmt_id)++;

  while(!in_char(CurTok, terminal_tokens))
  {
    if (SeenTabs <= cur_level_tabs && CurTok != tok_space)
      break;
    Bodies.push_back(std::move(ParseExpression(parser_struct, class_name)));
    IsAsync.push_back(false);
    handle_tok_space();
  }


  return std::make_unique<FinishExprAST>(std::move(Bodies),
                                         std::move(IsAsync));
}


std::unique_ptr<ExprAST> ParseOpExpr(Parser_Struct *parser_struct, std::string class_name) { 
    getNextToken(); // eat op
    Data_Tree Return;
    std::string data_type = IdentifierStr; 

    if(CurTok!=tok_data&&CurTok!=tok_struct)
        LogError(parser_struct->line, "Op expected return type.");
    bool is_struct=(CurTok==tok_struct);
    Return = ParseDataTree(data_type, is_struct, parser_struct);

    if(CurTok!=tok_identifier)
        LogError(parser_struct->line, "Op expected name.");
    fn_ret_dt[IdentifierStr] = Return;

    getNextToken(); // eat name
    
    return std::make_unique<NumberExprAST>(0.0f);
}


std::unique_ptr<ExprAST> ParseProtoExpr(Parser_Struct *parser_struct, std::string class_name) { 
    getNextToken(); // eat proto
    Data_Tree Return;
    std::string Name;
    std::vector<std::string> ArgNames;
    std::vector<Data_Tree> Types;
    ArgNames.push_back("scope_struct");
    Types.push_back(Data_Tree("Scope_Struct"));

 
    std::string data_type = IdentifierStr; 

    if(CurTok!=tok_data&&CurTok!=tok_struct)
        LogError(parser_struct->line, "Prototype expected return type.");

    bool is_struct=(CurTok==tok_struct);
    Return = ParseDataTree(data_type, is_struct, parser_struct);

    if(CurTok!=tok_identifier)
        LogError(parser_struct->line, "Prototype expected name.");

    if (IdentifierStr=="sys") {
        ArgNames.clear();  
        Types.clear();  
        getNextToken(); // eat name
    }

    Name = IdentifierStr;
    getNextToken(); // eat name
                    
    if(CurTok!='(')
        LogError(parser_struct->line, "Prototype expected (.");
    getNextToken(); // eat (
    
    if(CurTok!=tok_data&&CurTok!=tok_struct&&CurTok!=')')
        LogError(parser_struct->line, "Prototype expected either a data type or ).");

    int arg_id = 1;
    while (CurTok==tok_data||CurTok==tok_struct) {
        is_struct=(CurTok==tok_struct);
        data_type = IdentifierStr; 
        Types.push_back(ParseDataTree(data_type, is_struct, parser_struct));
        ArgNames.push_back(std::to_string(arg_id++));
        if (CurTok==',')
            getNextToken();
        if (CurTok==tok_space)
            getNextToken();
    }

    if(CurTok!=')')
        LogError(parser_struct->line, "Prototype expected ).");
    getNextToken(); // eat )

    if (Function *F = TheModule->getFunction(Name)) {
        if (F->isDeclaration())
            F->eraseFromParent();
        fn_ret_dt[Name] = Return;
    }

    FunctionProtos[Name] = std::make_unique<PrototypeAST>(parser_struct, Name, Return, "", "",
                                                std::move(ArgNames),
                                                std::move(Types),
                                                false, 0, true);

    if (begins_with(Name, "map_get_"))
        PriorityProtos[Name] = FunctionProtos[Name].get(); 
    

    return std::make_unique<NumberExprAST>(0.0f);
}


std::unique_ptr<ExprAST> ParseMainExpr(Parser_Struct *parser_struct, std::string class_name) { 


  int cur_level_tabs = SeenTabs;
  
  getNextToken(); // eat main

  std::vector<std::unique_ptr<ExprAST>> Body;
  std::vector<bool> IsAsync;


  // Codegen async functions
  // Body.push_back(std::make_unique<LibImportExprAST>("std_lib", false, parser_struct));
  for (int i=0; i<has_previous_async; ++i)
    Body.push_back(std::make_unique<AsyncFnPriorExprAST>());  
  

  if (CurTok!=tok_space)
    LogError(parser_struct->line, "\"main\" requires a line break.");

  getNextToken(); 

  handle_tok_space();

  bool has_safe_point=false;
  while(!in_char(CurTok, terminal_tokens))
  {
    if (SeenTabs <= cur_level_tabs && CurTok != tok_space)
      break;

    auto body = std::move(ParseExpression(parser_struct, class_name));

    bool has_call_or_loop = body->GetNeedGCSafePoint();
    if(has_call_or_loop && !has_safe_point) {
        has_safe_point=true;
        Body.push_back(std::make_unique<GCSafePointExprAST>(parser_struct));
    }

    Body.push_back(std::move(body));
    handle_tok_space();
  }

  return std::make_unique<MainExprAST>(std::move(Body));
}





std::unique_ptr<ExprAST> ParseNewList(Parser_Struct *parser_struct, std::string class_name) {

  int cur_level_tabs = SeenTabs;
  getNextToken(); // [

  std::string element_type;
  bool is_interval=false;
  std::vector<std::unique_ptr<ExprAST>> Elements, Finishes;
  if (CurTok != ']') {
    while (true) {


      if (auto element = ParseExpression(parser_struct, class_name, false))
        Elements.push_back(std::move(element));
      else
        return nullptr;

      if (is_interval&&CurTok!=tok_double_dot) {

        LogErrorBreakLine(parser_struct->line, "\[x..y\,z] expression missing .. for a certain dim.");
        return nullptr;  
      }

      if (CurTok==tok_double_dot) {
          getNextToken(); // eat ..
          if (CurTok=='.')
              getNextToken(); 
          is_interval=true;

          if (auto element = ParseExpression(parser_struct, class_name, false))
            Finishes.push_back(std::move(element));
      }

      if (CurTok == ']')
        break;

      if (CurTok != ',') {
        LogErrorBreakLine(parser_struct->line, "Expected \",\" or \"]\" at the new tuple expression. Got " + ReverseToken(CurTok));
        return nullptr;
      }
      getNextToken();
    }
  }   
  getNextToken(); // ]




  if (is_interval) {
      std::vector<std::unique_ptr<ExprAST>> var_names;
      if (cur_level_tabs==SeenTabs) {
        while(CurTok==tok_identifier) {
            if (auto element = ParseExpression(parser_struct, class_name, false))
                var_names.push_back(std::move(element));
            if(CurTok!=',')
                break;
            getNextToken(); // eat ,
        }
      }
      std::vector<std::unique_ptr<ExprAST>> Body;
      Parser_Struct *loop_parser_struct = parser_struct->Copy();
      uint64_t scope_depth = parser_struct->scope_depth++;
      uint64_t cstmtid = (*parser_struct->control_stmt_id)++;
      Body = ParseIndentedBodies(loop_parser_struct, cur_level_tabs, class_name);

      return std::make_unique<IntervalLoopExprAST>(parser_struct, std::move(Elements), std::move(Finishes), std::move(Body), std::move(var_names),
              scope_depth, cstmtid);
  }
  return std::make_unique<NewVecExprAST>(parser_struct,std::move(Elements), "array");
}

std::unique_ptr<ExprAST> ParseView(std::unique_ptr<ExprAST> elem_offset_stmt,
                                    Parser_Struct *parser_struct, std::string class_name) {

    if(CurTok!=',')
        LogError(parser_struct->line, "view expression expected \',\'");
    // std::cout << "" << CurTok << "\n";

    getNextToken(); // ,
    std::unique_ptr<ExprAST> size_stmt = ParseExpression(parser_struct, class_name, false);
    // std::cout << "" << CurTok << "|" << ReverseToken(CurTok) << "\n";
    getNextToken(); // }
    return std::make_unique<ViewExprAST>(std::move(elem_offset_stmt), std::move(size_stmt), parser_struct);
}

std::unique_ptr<ExprAST> ParseBrackets(Parser_Struct *parser_struct, std::string class_name) {
    getNextToken(); // {
    std::unique_ptr<ExprAST> stmt_1 = ParseExpression(parser_struct, class_name, false);
    if (CurTok==',')
        return ParseView(std::move(stmt_1), parser_struct, class_name);
    return ParseNewDict(std::move(stmt_1), parser_struct, class_name);
}

std::unique_ptr<ExprAST> ParseNewDict(std::unique_ptr<ExprAST> elem_offset_stmt,
                    Parser_Struct *parser_struct, std::string class_name) {

  
  getNextToken(); // {
  std::vector<std::unique_ptr<ExprAST>> Keys, Elements;
  if (CurTok != '}') {
    while (true) {
      // std::cout << "CURRENT TOKEN: " << ReverseToken(CurTok) << ".\n";
      std::string element_type;

      if (auto key = ParseExpression(parser_struct, class_name, false))
        Keys.push_back(std::move(key));
      else {
        LogError(parser_struct->line, "Expected an expression at the dict key.");
        return nullptr;
      }


      if (CurTok!=':')
      {
        LogError(parser_struct->line, "Expected \":\" at the dict expression.");
        return nullptr;
      }
      getNextToken(); //:


      if (auto element = ParseExpression(parser_struct, class_name, false)) {
        element_type = element->GetDataTree().Type;

        
        Elements.push_back(std::move(element));
      } 
      else
        return nullptr;

      if (CurTok == '}')
        break;
      if (CurTok != ',')
      {
        LogError(parser_struct->line, "Expected \",\" or \"}\" at the dict expression.");
      }
      getNextToken();
    }
  }   
  getNextToken(); // }

  
  Elements.push_back(std::make_unique<StringExprAST>(parser_struct,"TERMINATE_VARARG"));

  return std::make_unique<NewDictExprAST>(std::move(Keys), std::move(Elements), "dict", parser_struct);
}



inline std::vector<std::unique_ptr<ExprAST>> Parse_Argument_List(Parser_Struct *parser_struct, std::string class_name, std::string expression_name)
{
  std::vector<std::unique_ptr<ExprAST>> Args;
  if(CurTok!='(')
  {
    LogError(parser_struct->line, "Expected ( afther the method name of the " + expression_name + " Expression.");
    return std::move(Args);
  }

  
  getNextToken(); // eat (
  if (CurTok == tok_space)
      getNextToken();
  if (CurTok != ')') {
    while (true) {
      if (auto Arg = ParseExpression(parser_struct, class_name))
      {
        //std::cout << "Parsed arg " << Arg->GetName() << "\n";
        Args.push_back(std::move(Arg));
      } 
      else
        return std::move(Args);

      if (CurTok == tok_space)
          getNextToken();
      if (CurTok == ')')
        break;
      if (CurTok != ',') {
        LogErrorBreakLine(parser_struct->line, "Expected ')' or ',' on the Function Call arguments list.");
        return std::move(Args);
      }
      if (CurTok == tok_space)
          getNextToken();
      getNextToken();
    }
  } 
  
  // Eat the ')'.
  getNextToken();

  return std::move(Args);
}



std::optional<std::vector<std::unique_ptr<ExprAST>>> Parse_Arguments(Parser_Struct *parser_struct, std::string class_name)
{
  getNextToken(); // eat (
  std::vector<std::unique_ptr<ExprAST>> Args;
  if (CurTok != ')') {
    while (true) {
      if (CurTok=='>') {
        getNextToken(); // eat >
        std::unique_ptr<ExprAST> inner_vec;
        inner_vec = ParseExpression(parser_struct, class_name, false);

        auto Arg = std::make_unique<SplitParallelExprAST>(std::move(inner_vec));
        Args.push_back(std::move(Arg));
      }
      else if (CurTok==':') {
        getNextToken(); // eat :
        std::unique_ptr<ExprAST> inner_vec;
        inner_vec = ParseExpression(parser_struct, class_name, false);
        
        auto Arg = std::make_unique<SplitStridedParallelExprAST>(std::move(inner_vec));
        Args.push_back(std::move(Arg));
      }
      else if (CurTok=='[')
        Args.push_back(std::move(ParseNewList(parser_struct, class_name)));

      else if (CurTok==tok_data) {
        getNextToken();
        // type cast
        if (CurTok=='(') {
          std::unique_ptr<Nameable> nameable = std::make_unique<Nameable>(parser_struct, IdentifierStr, 1);
          nameable->AddNested(
                  std::make_unique<NameableRoot>(parser_struct));
          Args.push_back(ParseCallExpr(parser_struct, std::move(nameable), class_name, 2));
        } else // type id
            Args.push_back(std::make_unique<IntExprAST>(data_name_to_type()[IdentifierStr]));
      }
      else if (auto Arg = ParseExpression(parser_struct, class_name, false)) {
        if (auto BinExpr = dynamic_cast<BinaryExprAST*>(Arg.get())) {
            if (BinExpr->Op=='=') {
                Arg = std::make_unique<PositionalArgExprAST>(parser_struct, BinExpr->LHS->GetName(), std::move(BinExpr->RHS));
            }
            
        }

        Args.push_back(std::move(Arg));
      }        
      else
        return {};

      if (CurTok == ')')
        break;

      if (CurTok != ',')
      {
        LogErrorBreakLine(parser_struct->line, "Expected ')' or ',' on the call arguments list.");
        return std::nullopt;
      }
      getNextToken();
    }
  }
  // Eat the ')'.
  getNextToken();
  return std::move(Args);
}









std::unique_ptr<ExprAST> ParseVarExpr(Parser_Struct *parser_struct, std::string suffix, std::string class_name) {
  std::string data_type = suffix + "var";

  getNextToken(); // eat var token.

  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
  std::vector<std::unique_ptr<ExprAST>> notes;


  // Get the Notes vector
  if (CurTok == '[') {
    return LogErrorBreakLine(parser_struct->line, "Cannot use notes inside a var data type.");
  }


  std::string pre_dot="";
  bool is_self = false;
  if (CurTok == tok_self)
  {
    is_self=true; //TODO: set self per VarName instead.
    getNextToken(); // get self
    getNextToken(); // get dot
  }

  if (CurTok != tok_identifier)
    return LogError(parser_struct->line, "Expected " + data_type + " identifier name.");



  while (true) {
    std::string Name = IdentifierStr;


    getNextToken(); // eat identifier.

    


    std::unique_ptr<ExprAST> Init;
    if (CurTok == '=' || CurTok == tok_arrow) {
      bool is_message = CurTok==tok_arrow;
      getNextToken(); // eat the '='.
      Init = ParseExpression(parser_struct, class_name);
      Init->SetIsMsg(is_message);
      if (!Init)
        return nullptr;
    } else
      Init = std::make_unique<NullPtrExprAST>();

    VarNames.push_back(std::make_pair(Name, std::move(Init)));

    // End of var list, exit loop.
    if (CurTok != ',')
      break;
    getNextToken(); // eat the ','.

    if (CurTok != tok_identifier)
      return LogError(parser_struct->line, "Expected " + data_type + " identifier name(s).");
  }


  auto aux = std::make_unique<UnkVarExprAST>(parser_struct, std::move(VarNames), data_type,
                                             std::move(notes));
  aux->SetSelf(is_self);
  aux->SetPreDot(pre_dot);
  
  

  return aux;
}





std::unique_ptr<ExprAST> ParseTupleExpr(Parser_Struct *parser_struct, std::string class_name) {
  

  // std::string data_type = IdentifierStr;
  // getNextToken(); // eat tuple token.


   
  // std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
  // std::vector<std::string> types;



  // if(CurTok!='<'&&data_type=="tuple")
  //   return LogErrorBreakLine(parser_struct->line, "Tuple definition expects its data types.");

  // Data_Tree data_tree;
  // if (CurTok=='<')
  //  data_tree = Parse_Data_Type(data_type, parser_struct);
  // else
  //   data_tree = Data_Tree(data_type);


  // std::string pre_dot="";
  // bool is_self = false;
  // bool is_attr = false;
  // if (CurTok == tok_self)
  // {
  //   is_self=true; //TODO: set self per VarName instead.
  //   getNextToken();
  // }
  // if (CurTok == tok_class_attr)
  // {
  //   is_attr=true;
  //   pre_dot = IdentifierStr;
  //   getNextToken();
  // }

  // if (CurTok != tok_identifier)
  //   return LogError(parser_struct->line, "Expected " + data_type + " identifier name. Got token: " + ReverseToken(CurTok));



  // while (true) {
  //   std::string Name = IdentifierStr;


  //   std::string prefix_datatype = Extract_List_Prefix(data_type);
  //   if ((ends_with(data_type, "_list")||ends_with(data_type,"_dict")) && !in_vec(prefix_datatype, data_tokens) )
  //     Object_toClass[parser_struct->fn()][IdentifierStr] = prefix_datatype;
  //   typeVars[parser_struct->fn()][IdentifierStr] = data_type;
  //   getNextToken(); // eat identifier.

  

  //   std::unique_ptr<ExprAST> Init;
  //   if (CurTok == '=')
  //   {
  //     getNextToken(); // eat the '='.
  //     Init = ParseExpression(parser_struct, class_name);
  //     if (!Init)
  //       return nullptr;
  //   } else
  //     Init = std::make_unique<NullPtrExprAST>();

  //   VarNames.push_back(std::make_pair(Name, std::move(Init)));

  //   // End of var list, exit loop.
  //   if (CurTok != ',')
  //     break;
  //   getNextToken(); // eat the ','.

  //   if (CurTok != tok_identifier)
  //     return LogError(parser_struct->line, "Expected " + data_type + " identifier name(s). Got token: " + ReverseToken(CurTok)); 
  // }

  // // if(data_type=="tuple")
  //   auto aux = std::make_unique<TupleExprAST>(parser_struct, std::move(VarNames), data_type, data_tree);
  // // if(data_type=="list")
  // //   auto aux = std::make_unique<ListExprAST>(parser_struct, std::move(VarNames), data_type, data_tree);
  // // if(data_type=="dict")
  // //   auto aux = std::make_unique<TupleExprAST>(parser_struct, std::move(VarNames), data_type, data_tree);
  // aux->SetSelf(is_self);
  // aux->SetIsAttribute(is_attr);
  // aux->SetPreDot(pre_dot);
 
  // return aux;
  return nullptr;
}






std::unique_ptr<ExprAST> ParseDataExpr(Parser_Struct *parser_struct, std::string class_name) {
  bool is_owned=false, is_view=false;

  bool is_struct=(CurTok==tok_struct);

  std::string data_type = IdentifierStr; 
  Data_Tree data_tree = ParseDataTree(data_type, is_struct, parser_struct,
                            is_owned, is_view);
  data_tree.is_own = is_owned;



  std::vector<std::pair<std::string, std::unique_ptr<ExprAST>>> VarNames;
  std::vector<std::unique_ptr<ExprAST>> notes;
  bool has_notes=false;
    
  if (CurTok=='(') {
      std::unique_ptr<Nameable> nameable = std::make_unique<Nameable>(parser_struct, data_type, 0);
      nameable->AddNested(std::make_unique<NameableRoot>(parser_struct));
      return ParseCallExpr(parser_struct, std::move(nameable), class_name, 1);
  }

  // todo: maybe return as type id
  // if (!in_vec(CurTok, {'[', tok_self, tok_identifier})) {}
  



  std::string pre_dot="";
  bool is_self = false;
  

  if (CurTok==tok_self)
  {
    is_self=true; //TODO: set self per VarName instead.
    getNextToken(); // eat self
    getNextToken(); // eat dot
  }

  if (CurTok != tok_identifier)
    return LogError(parser_struct->line, "Expected " + data_type + " identifier name.");



  while (true) {
    std::string Name = IdentifierStr;


    std::string prefix_datatype = Extract_List_Prefix(data_type);


    if ((ends_with(data_type, "_list")||ends_with(data_type,"_dict")) && !in_vec(prefix_datatype, data_tokens) )
      Object_toClass[parser_struct->fn()][IdentifierStr] = Data_Tree(prefix_datatype);

    getNextToken(); // eat identifier.

    


    std::unique_ptr<ExprAST> Init;
    if (CurTok=='='||CurTok==tok_arrow)
    {
      bool is_message = CurTok==tok_arrow;
      getNextToken(); // eat the '='.
      Init = ParseExpression(parser_struct, class_name);
      Init->SetIsMsg(is_message);
      if (!Init)
        return nullptr;
    } else {
      if (data_tree.is_array||data_tree.is_buffer)
        Init = std::make_unique<NullPtrExprAST>();
      else if (data_type=="float")
        Init = std::make_unique<NumberExprAST>(0.0f);
      else if (data_type=="bf16")
        Init = std::make_unique<NumberExprAST>(0.0f);
      else if (in_vec(data_type, {"int", "i16", "i8", "i64"}))
        Init = std::make_unique<IntExprAST>(0);
      else if (data_type=="bool")
        Init = std::make_unique<BoolExprAST>(false);
      else
        Init = std::make_unique<NullPtrExprAST>();
    }
    VarNames.push_back(std::make_pair(Name, std::move(Init)));

    // End of var list, exit loop.
    if (CurTok != ',')
      break;
    getNextToken(); // eat the ','.

    if (CurTok != tok_identifier)
      return LogError(parser_struct->line, "Expected " + data_type + " identifier name(s).");
  }



  auto aux = std::make_unique<DataExprAST>(
          parser_struct, std::move(VarNames),
          data_type, data_tree, has_notes,
          is_struct, is_owned, std::move(notes));
  aux->SetSelf(is_self);
  
  

  return aux;
}



std::unique_ptr<ExprAST> ParseNewExpr(Parser_Struct *parser_struct, std::string class_name, int memory_type, std::unique_ptr<ExprAST> MeminferExpr=nullptr) {
    if (memory_type!=unkmemTy)
        getNextToken(); // eat new/own

    if(CurTok!=tok_data&&Classes.count(IdentifierStr)==0) {
        if (!(tokenizer->has_lib_file && CurTok==tok_identifier))
            return LogErrorBreakLine(parser_struct->line, "Expected data name at new expression. Got token: " + ReverseToken(CurTok));
    }
                
    std::string IdName = IdentifierStr;
    getNextToken(); // eat data name

    if(CurTok!='(')
        return LogErrorBreakLine(parser_struct->line, "Expected \"(\" at new expression.");

    auto Args = Parse_Arguments(parser_struct, class_name);    
    return std::make_unique<NewExprAST>(parser_struct, IdName, std::move(*Args), memory_type, std::move(MeminferExpr));
}



std::unique_ptr<ExprAST> ParseMemInferExpr(Parser_Struct *parser_struct, std::string class_name) {
    getNextToken(); // eat ~
    std::vector<std::unique_ptr<ExprAST>> v;

    v.push_back(ParseExpression(parser_struct,class_name,false));

    if (CurTok==',') {
        getNextToken();
        v.push_back(ParseExpression(parser_struct,class_name,false));
    }

    return ParseNewExpr(parser_struct, class_name, unkmemTy,
            std::make_unique<MeminferExpr>(parser_struct, std::move(v)));
}





















std::unique_ptr<ExprAST> ParseLayoutExpr(Parser_Struct *parser_struct, std::string class_name) {
  getNextToken(); // eat layout
  
  uint16_t type;
  std::vector<std::unique_ptr<CompiledArgs>> const_args;
  bool smem=false;

  if (CurTok!='<')
      LogError(parser_struct->line, "Layout expected <");
  getNextToken(); // eat <
  

  if (CurTok!=tok_data)
      LogError(parser_struct->line, "Layout expected type");
  type = data_name_to_type()[IdentifierStr];
  getNextToken(); // eat type


  while(CurTok==',') {
      getNextToken(); // eat ,
      if (IdentifierStr=="smem") {
          smem = true;
          getNextToken();
      }
      else if (CurTok==tok_int) {
          const_args.push_back(std::make_unique<CompiledArgs>(Data_Tree("int"), std::to_string(NumVal)));
          getNextToken();
      }
      else {
          const_args.push_back(std::make_unique<CompiledArgs>(Data_Tree("expr"), "expr", std::move(ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, false))));

          // const_args.push_back(std::make_unique<CompiledArgs>(Data_Tree("str"), IdentifierStr));
          // getNextToken();
      }
  }

  if (CurTok!='>')
      LogError(parser_struct->line, "Layout expected >");
  getNextToken(); // eat >

  auto args = Parse_Arguments(parser_struct, class_name);

  return std::make_unique<LayoutExprAST>(parser_struct, type,
                std::move(const_args), std::move(*args), smem);
}















std::unique_ptr<ExprAST> ParseLockExpr(Parser_Struct *parser_struct, std::string class_name) {
  int cur_level_tabs = SeenTabs;
  getNextToken(); // eat the lock.


  std::string Name = "mutex";
  if (CurTok==tok_str) {
    Name = IdentifierStr;
    getNextToken(); // eat lock string "" name
  }

  
  if (lockVars.count(Name) == 0)
    lockVars[IdentifierStr] = new SpinLock();
  
  
  
  std::vector<std::unique_ptr<ExprAST>> Body = ParseIndentedBodies(parser_struct, cur_level_tabs, class_name);


  return std::make_unique<LockExprAST>(std::move(Body), Name);
}






std::unique_ptr<ExprAST> ParseRetExpr(Parser_Struct *parser_struct, std::string class_name) {
  getNextToken(); //eat return

  std::vector<std::unique_ptr<ExprAST>> Vars;

  std::unique_ptr<ExprAST> expr;



  if (CurTok==tok_space)  {
    getNextToken();
    return make_unique<RetExprAST>(std::move(Vars), parser_struct);
  }
  
  while(true) {
    if (CurTok==tok_number) {
      expr = std::make_unique<NumberExprAST>(NumVal);
      getNextToken();
    } else if (CurTok==tok_int) {
      expr = std::make_unique<IntExprAST>(NumVal);
      getNextToken();
    }
    else
      expr = ParseExpression(parser_struct, class_name, false);
    
    Vars.push_back(std::move(expr));
    if(CurTok!=',')
      break;
    getNextToken(); // eat ,
  }

  return make_unique<RetExprAST>(std::move(Vars), parser_struct);
}


std::unique_ptr<ExprAST> ParseLaunch(Parser_Struct *parser_struct, std::string class_name) {
    getNextToken();


    if (CurTok!='[')
        return LogErrorBreakLine(parser_struct->line, "launch expects grid size");
    auto grid = ParseNewList(parser_struct, class_name);

    if (CurTok!='[')
        return LogErrorBreakLine(parser_struct->line, "launch expects block size");
    auto block = ParseNewList(parser_struct, class_name);


    std::string fn_name = IdentifierStr;
    std::unique_ptr<ExprAST> smem;
    if (gpu_fn.count(IdentifierStr)==0)
        smem = ParseExpression(parser_struct, class_name);
    else
        smem = std::make_unique<IntExprAST>(0);

    fn_name = IdentifierStr;
    std::unique_ptr<ExprAST> stream=nullptr;
    if (gpu_fn.count(IdentifierStr)==0) {
        stream = ParseExpression(parser_struct, class_name);
    }
    fn_name = IdentifierStr;

    if (gpu_fn.count(IdentifierStr)==0)
        LogError(parser_struct->line, "Gpu kernel " + IdentifierStr + " not found.");

    getNextToken();

    auto args = Parse_Arguments(parser_struct, class_name);


    auto CompiledArgs = Parse_Compile_Args(parser_struct, class_name);


    return make_unique<LaunchExprAST>(parser_struct, std::move(grid), 
                    std::move(block), std::move(smem), std::move(stream),
                    std::move(*args), CompiledArgs, fn_name);
}




/// primary
///   ::= identifierexpr
///   ::= numberexpr
///   ::= parenexpr
///   ::= ifexpr
///   ::= forexpr
std::unique_ptr<ExprAST> ParsePrimary(Parser_Struct *parser_struct, std::string class_name, bool can_be_list) {
  // std::cout << "tok " << CurTok << " | " << ReverseToken(CurTok) << "\n";
  switch (CurTok) {
  default:
    //return std::move(std::make_unique<NumberExprAST>(0.0f));
    return LogErrorT(parser_struct->line, CurTok);
  case tok_eof:
    return std::make_unique<EmptyStrExprAST>();
  case tok_identifier:
  {
    if(Classes.count(IdentifierStr)>0)
      return ParseObjectInstantiationExpr(parser_struct, class_name);
    return ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, can_be_list);
  }
  case '$':
    return ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, can_be_list);
  case '&':
    return ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, can_be_list);
  case '~':
    return ParseMemInferExpr(parser_struct, class_name);
  case tok_self:
    return ParseNameableExpr(parser_struct, std::make_unique<NameableRoot>(parser_struct), class_name, can_be_list);
  case tok_number:
    return ParseNumberExpr(parser_struct);
  case tok_number_double_dot:
    return ParseNumberExpr(parser_struct,true);
  case tok_finf:
    return ParseNumberExpr(parser_struct,false,true);
  case tok_int:
    return ParseIntExpr(parser_struct);
  case tok_int_double_dot:
    return ParseIntExpr(parser_struct,true);
  case tok_inf:
    return ParseIntExpr(parser_struct,false,true);
  case tok_lutlo:
    return ParseLutLoExpr(parser_struct);
  case tok_luthi:
    return ParseLutHiExpr(parser_struct);
  case tok_hexa:
    return ParseHexaExpr(parser_struct);
  case tok_bool:
    return ParseBoolExpr(parser_struct);
  case tok_str:
    return ParseStringExpr(parser_struct);
  case tok_char:
    return ParseCharExpr(parser_struct);
  case tok_nil:
    return ParseNilExpr(parser_struct);
  case '(':
    return ParseParenExpr(parser_struct);
  case tok_if:
    return ParseIfExpr(parser_struct, class_name);
  case tok_for:
    return ParseForExpr(parser_struct, class_name);
  case tok_while:
    return ParseWhileExpr(parser_struct, class_name);
  case tok_break:
    return ParseBreakExpr(parser_struct);
  case tok_continue:
    return ParseContinueExpr(parser_struct);
  case tok_async_finish:
    return ParseFinishExpr(parser_struct, class_name);
  case tok_async:
    return ParseAsyncExpr(parser_struct, class_name);
  case tok_asyncs:
    return ParseAsyncsExpr(parser_struct, class_name);
  case tok_spawn:
    return ParseSpawnExpr(parser_struct, class_name);
  case tok_lock:
    return ParseLockExpr(parser_struct, class_name);
  case tok_layout:
    return ParseLayoutExpr(parser_struct, class_name);
  // case tok_op:
  //   return ParseOpExpr(parser_struct, class_name);
  // case tok_proto:
  //   return ParseProtoExpr(parser_struct, class_name);
  case tok_main:
    return ParseMainExpr(parser_struct, class_name);
  case tok_ret:
    return ParseRetExpr(parser_struct, class_name);
  case tok_view:
    return ParseDataExpr(parser_struct, class_name);
  case tok_owned:
    return ParseDataExpr(parser_struct, class_name);
  case tok_data:
    return ParseDataExpr(parser_struct, class_name);
  case tok_channel:
    return ParseChannelExpr(parser_struct, class_name);
  case tok_new:
    return ParseNewExpr(parser_struct, class_name, 0);
  case tok_own:
    return ParseNewExpr(parser_struct, class_name, 1);
  case tok_struct:
    return ParseDataExpr(parser_struct, class_name);
  case tok_var:
    return ParseVarExpr(parser_struct, "", class_name);
  case tok_const:
    return ParseConstExpr(parser_struct, class_name);
  case tok_launch:
    return ParseLaunch(parser_struct, class_name);
  case '[':
    return ParseNewList(parser_struct, class_name);
  case '{':
    return ParseBrackets(parser_struct, class_name);
  // case '{':
  //   return ParseNewDict(parser_struct, class_name);
  case tok_space:
    getNextToken();
    return ParsePrimary(parser_struct ,class_name, can_be_list);
  }
}



/// unary
///   ::= primary
///   ::= '!' unary
std::unique_ptr<ExprAST> ParseUnary(Parser_Struct *parser_struct, std::string class_name, bool can_be_list) {
  // std::cout <<"Parse unary got can_be_list: " << can_be_list <<  "\n";
  // If the current token is not an operator, it must be a primary expr.
  
  if ((!isascii(CurTok) || CurTok=='$' || CurTok=='&' || CurTok=='~' || CurTok == '(' || CurTok == ',' || CurTok == '[' || CurTok == '{' || CurTok=='<' || CurTok=='>' || CurTok==':')&&CurTok!=tok_not)
  {
    // std::cout << "Returning, non-ascii found.\n";
    // std::cout << "" << CurTok << "|" << ReverseToken(CurTok) << "\n";
    // if(CurTok=='>'||CurTok=='^')
    // {
    //   std::cout << "PARALELIZE VECTOR AT UNARY" << ".\n";
    // }
    return ParsePrimary(parser_struct, class_name, can_be_list);
  }

  
  // If this is a unary operator, read it.
  int Opc = CurTok;
  
  
  getNextToken();
  if (auto Operand = ParseUnary(parser_struct, class_name, can_be_list))
    return std::make_unique<UnaryExprAST>(Opc, std::move(Operand), parser_struct);
  
  return nullptr;
}


std::unique_ptr<ExprAST> ParseReduce(Parser_Struct *parser_struct,
                                              std::unique_ptr<ExprAST> LHS,
                                              std::string class_name) {
    getNextToken(); // eat reduce
    int Op = CurTok;
    getNextToken(); // eat op

    return std::make_unique<ReduceExprAST>(parser_struct, std::move(LHS), Op, "reduce");
}

std::unique_ptr<ExprAST> ParseScan(Parser_Struct *parser_struct,
                                              std::unique_ptr<ExprAST> LHS,
                                              std::string class_name) {
    getNextToken(); // eat scan
    int Op = CurTok;
    getNextToken(); // eat op

    return std::make_unique<ReduceExprAST>(parser_struct, std::move(LHS), Op, "scan");
}


std::unique_ptr<LambdaExprAST> ParseLambda(Parser_Struct *parser_struct, std::string lambda_fn, std::string class_name) {

    std::vector<std::string> args;
    if (parser_struct->gpu==0)
        args.push_back("scope_struct");
    args.push_back(IdentifierStr);
    getNextToken();
    while (CurTok==',') {
        getNextToken(); // eat ,
        args.push_back(IdentifierStr);
        getNextToken();
    }

    if (CurTok!=':') {
        LogErrorBreakLine(parser_struct->line, "mapit expected :");
        return nullptr;
    }
    getNextToken(); // eat :
    return std::make_unique<LambdaExprAST>(parser_struct, lambda_fn, std::move(args));
}


std::unique_ptr<ExprAST> ParseMapit(Parser_Struct *parser_struct,
                                              std::unique_ptr<ExprAST> LHS,
                                              std::string class_name) {
    getNextToken(); // eat mapit

    std::string prev_fn = parser_struct->fn();
    std::string lambda_fn = parser_struct->fn() + \
                            "_lambda_" + std::to_string(parser_struct->line);

    auto lambda = ParseLambda(parser_struct, lambda_fn, class_name);
    auto mapit_expr = std::make_unique<MapitExprAST>(parser_struct, std::move(LHS), std::move(lambda));

    parser_struct->fnname = new Fnname(lambda_fn);
    parser_struct->base_name = lambda_fn;
    auto body = ParseExpression(parser_struct, class_name);
    parser_struct->fnname = new Fnname(prev_fn);
    parser_struct->base_name = prev_fn;
    mapit_expr->Lambda->Body = std::move(body);

    return std::move(mapit_expr);
}

std::unique_ptr<ExprAST> ParseFunctionalOp(Parser_Struct *parser_struct,
                                              std::unique_ptr<ExprAST> LHS,
                                              std::string class_name) {

    switch (CurTok) {
        case (tok_reduce):
            return ParseReduce(parser_struct, std::move(LHS), class_name);
        case (tok_scan):
            return ParseScan(parser_struct, std::move(LHS), class_name);
        case (tok_mapit):
            return ParseMapit(parser_struct, std::move(LHS), class_name);
        default:
            return nullptr;
    }
}


/// binoprhs
///   ::= ('+' unary)*
std::unique_ptr<ExprAST> ParseBinOpRHS(Parser_Struct *parser_struct, int ExprPrec,
                                              std::unique_ptr<ExprAST> LHS,
                                              std::string class_name) {
  int LhsTok = 0;
  int RhsTok = 0;

  std::string LName, RName;
  


  while (true) {
    while (in_vec(CurTok, functional_tokens))
        LHS = ParseFunctionalOp(parser_struct, std::move(LHS), class_name);


    // If this is a binop, find its precedence.
    int TokPrec = get_tokenPrecedence();
    // If this is a binop that binds at least as tightly as the current binop,
    // consume it, otherwise we are done.
    

    if (TokPrec < ExprPrec)
      return std::move(LHS);
    

    if (CurTok==tok_space || CurTok=='$'||CurTok=='&') {
      if(CurTok!='$'||CurTok=='&')
          getNextToken();
      // std::cout << "Returning tok space with " << SeenTabs << " tabs. \n\n\n";
      return std::move(LHS);
    }

    int BinOp = CurTok;




    if (CurTok==')')
      return std::move(LHS);

    
    getNextToken(); // eat binop
    if (CurTok==tok_number)
      RName = std::to_string(NumVal);
    else
      RName = IdentifierStr;


    // Get the Right Hand Side token for debugging only
    RhsTok = CurTok;

    
    auto RHS = ParseUnary(parser_struct, class_name, false); // Returns an identifier, number or expression result
    if (!RHS)
      return nullptr;


    // If BinOp binds less tightly with RHS than the operator after RHS, let
    // the pending operator take RHS as its LHS.
    int NextPrec = get_tokenPrecedence();
    

    if (TokPrec < NextPrec) {        
      RHS = ParseBinOpRHS(parser_struct, TokPrec + 1, std::move(RHS));
      if (!RHS)
        return nullptr;  
    }
     
    if (BinOp<=-85 && BinOp>=-89) {
        if (BinOp == tok_plus_plus) {
            std::cout << "uninimplemented ++ syntax sugar" << "\n";
        }
        else
            BinOp = sugar_ops[BinOp];
        std::unique_ptr<BinaryExprAST> LHS_ = std::make_unique<BinaryExprAST>(BinOp, std::move(LHS), std::move(RHS), parser_struct);
        LHS_->is_store_sugar = true;
        if (auto *rstmt = dynamic_cast<BinaryExprAST*>(LHS_->RHS.get()))
            rstmt->Parent = LHS_.get();
        LHS = std::move(LHS_);
    } else
        LHS = std::make_unique<BinaryExprAST>(BinOp, std::move(LHS), std::move(RHS), parser_struct);
    
    LhsTok = RhsTok;
  }
}


/// expression
///   ::= unary binoprhs
///
std::unique_ptr<ExprAST> ParseExpression(Parser_Struct *parser_struct, std::string class_name, bool can_be_list) {
  parser_struct->line = tokenizer->Line; 

  int pre_tabs = SeenTabs;
  
  auto LHS = ParseUnary(parser_struct, class_name, can_be_list);
  if (!LHS)
    return nullptr;

  if (CurTok!=tok_space && pre_tabs!=SeenTabs)
    return std::move(LHS);

  return ParseBinOpRHS(parser_struct, 0, std::move(LHS), class_name);
}


TemplateAST *ParseTemplateProto(Parser_Struct *parser_struct, std::string fn,
                                 Data_Tree ret_dt, bool is_op) {
  getNextToken(); // eat <

  std::vector<std::string> generic_args;
  while(true) {
      generic_args.push_back(IdentifierStr);
      getNextToken();
      if (CurTok=='>')
          break;
      else if (CurTok==',')
          getNextToken();
      else
          LogErrorBreakLine(parser_struct->line, "Template got expected , or >. Got token " + ReverseToken(CurTok));
  }
  getNextToken(); // eat >



  if (CurTok!='(')
      LogErrorBreakLine(parser_struct->line, "Template expected (, got: " + ReverseToken(CurTok));

  getNextToken(); // eat (
  std::vector<std::string> ArgNames;
  std::vector<Data_Tree> Types;

  int generic_count = 0;

  std::vector<std::unique_ptr<ExprAST>> Inits;
  while(true) {
    Data_Tree dt = Data_Tree(IdentifierStr);
    bool is_generic = in_vec(IdentifierStr, generic_args);
    getNextToken(); // arg name
    if (in_vec(CurTok, {'[', '<'}))
        dt = Parse_Data_Type(IdentifierStr, parser_struct, true);
    dt.is_generic = dt.is_generic || is_generic;
    if (dt.is_generic)
        generic_count++;

    Types.push_back(dt);
    ArgNames.push_back(IdentifierStr);
    getNextToken(); // arg name

    if (CurTok==')')
      break;
    else if (CurTok==',')
      getNextToken();
    else
      LogErrorBreakLine(parser_struct->line, "Template args expected , or ). Got token " + ReverseToken(CurTok));
  }
  getNextToken(); // eat )

  for (auto generic_arg : generic_args) {
      bool found = false;
      for (auto &type : Types) {
        if(type.Has(generic_arg)) {
            found=true;
            break;
        }
      }
      if (!found)
          LogError(parser_struct->line, "The generic type " + generic_arg +" has not been used.");
  }

  return new TemplateAST(parser_struct, fn, ret_dt, std::move(ArgNames),
                                       std::move(Types), is_op);
}

/// prototype
///   ::= id '(' id* ')'
///   ::= binary LETTER number? (id, id)
///   ::= unary LETTER (id)
std::unique_ptr<PrototypeAST> ParsePrototype(Parser_Struct *parser_struct, bool from_ctor) {
  std::string FnName="";
  if (parser_struct->class_name!="")
    FnName = parser_struct->class_name+"_";
  std::string _class, method;
  method = "";
  _class = parser_struct->class_name;

  bool is_compiler_main = (CurTok==tok_main&&!IsJIT);

  bool valid_fn_ret=!(!in_vec(IdentifierStr, data_tokens) && IdentifierStr!="layout" && Classes.count(IdentifierStr)==0 && !from_ctor &&!is_compiler_main);

  std::string return_type;
  Data_Tree return_data_type;
  if (from_ctor) {
      return_type = "int";
      return_data_type = Data_Tree("int");
  } else if (is_compiler_main) {
      return_type = "int";
      return_data_type = Data_Tree("int");
  } else {  
      return_type = IdentifierStr;
      return_data_type = Data_Tree(return_type);
      if(CurTok!=tok_data&&CurTok!=tok_struct\
                &&Classes.count(return_type)==0&&return_type!="layout") {
          return_data_type.is_generic=true;
      }
      getNextToken();
      if (CurTok=='<'||CurTok=='[')
        return_data_type = Parse_Data_Type(return_type, parser_struct, true);
  }
  

  unsigned Kind = 0; // 0 = identifier, 1 = unary, 2 = binary.
  unsigned BinaryPrecedence = 30;
  bool is_op=false;

  switch (CurTok) {
  default:
  {
    if (in_vec(CurTok, ops)) {
        is_op=true;
        FnName = op_map[CurTok];
        getNextToken();
        break;
    }
    return LogErrorProto(parser_struct->line, "Expected prototype function name.");
  }
  case tok_constructor:
    FnName += "__init__";
    method =  "__init__";
    Kind = 0;
    getNextToken();
    break;
  case tok_main:
    FnName += "main";
    method =  "main";
    Kind = 0;
    getNextToken();
    break;
  case tok_identifier:
    FnName += IdentifierStr;
    method = IdentifierStr;
    Kind = 0;
    getNextToken();
    break;
  case tok_unary:
    getNextToken();
    if (!isascii(CurTok))
      return LogErrorProto(parser_struct->line, "Expected valid ascii prototype unary operator");
    FnName += "unary";
    FnName += (char)CurTok;
    Kind = 1;
    getNextToken();
    break;
  case tok_binary:
    getNextToken();
    if (!isascii(CurTok))
      return LogErrorProto(parser_struct->line, "Expected valid ascii prototype binary operator");
    FnName += "binary";
    FnName += (char)CurTok;
    Kind = 2;
    getNextToken();

    // Read the precedence if present.
    if (CurTok == tok_number) {
      if (NumVal < 1 || NumVal > 100)
        return LogErrorProto(parser_struct->line, "Unexpected operator precedence: must be between [1, 100]");
      BinaryPrecedence = (unsigned)NumVal;
      getNextToken();
    }
    break;
  }

  if (parser_struct->gpu>0)
      gpu_fn[FnName] = 1;
  if (parser_struct->gpu==1)
      kernel_fn[FnName] = 1;

  parser_struct->fnname = new Fnname(FnName);
  parser_struct->base_name = FnName;


  std::string type;
  std::vector<std::string> ArgNames;
  std::vector<Data_Tree> Types;
  std::vector<std::unique_ptr<ExprAST>> Inits;

  if (parser_struct->gpu==0) {
        ArgNames.push_back("scope_struct");
        Types.push_back(Data_Tree("Scope_Struct"));
   } 

  if(is_compiler_main)
      return std::make_unique<PrototypeAST>(parser_struct, FnName,
                                            return_type, _class,
                                            method,
                                            std::move(ArgNames),
                                            std::move(Types),
                                            false,
                                            BinaryPrecedence);
  // <>() 
  if (CurTok=='<') {
      TemplateAST *tstmt = ParseTemplateProto(parser_struct, FnName, return_data_type, is_op);
      auto proto = std::make_unique<PrototypeAST>(parser_struct, "",
                                            return_type, "", "",
                                            std::move(ArgNames),
                                            std::move(Types),
                                            false,
                                            BinaryPrecedence);
      proto->CArgs = tstmt->CArgs;
      proto->is_generic = true;
      proto->Name = FnName;
      return std::move(proto);
  }


  if  (!valid_fn_ret){
    LogErrorNextFloatingBlock(parser_struct->line, "Expected function return type.");
    return nullptr;
  }


  if (CurTok != '(')
    return LogErrorProto(parser_struct->line, "Expected \"(\" at function prototype.");
  getNextToken(); // eat (
  if (CurTok == tok_space)
    getNextToken();

  bool has_generic=false;
  while (CurTok != ')') {
    if (IdentifierStr=="s"||IdentifierStr=="str")
      type="str";
    else if (IdentifierStr=="t"||IdentifierStr=="tensor")
      type="tensor";
    else if (IdentifierStr=="b"||IdentifierStr=="bool")
      type="bool";
    else if (IdentifierStr=="i"||IdentifierStr=="int")
      type="int";
    else if (IdentifierStr=="f"||IdentifierStr=="float")
      type="float";
    else
      type=IdentifierStr;

    if (IdentifierStr!="s" && IdentifierStr!="t" && IdentifierStr!="f" && IdentifierStr!="i" && (!in_vec(IdentifierStr, data_tokens) && (!in_vec(IdentifierStr, compound_tokens))) && IdentifierStr!="layout" && IdentifierStr!="channel" && Classes.count(type)==0)
      LogErrorProto_to_comma(parser_struct->line, "Prototype var type must be s, t, i, f or a data type. Got " + IdentifierStr);
    else {
      std::string data_type = type;

      Data_Tree data_tree = ParseDataTree(type, in_vec(type, compound_tokens), parser_struct);

      std::string IdName = IdentifierStr;

      if (type=="layout") {
          has_generic = true;
          Fn_Compiled_Args[FnName].push_back(std::make_unique<CompiledArgs>(data_tree, IdName));
      }

      if(CurTok==tok_identifier) { 
        Types.push_back(data_tree);
        getNextToken(); // get arg name;
      }
      else if(CurTok==tok_channel) {
        Data_Tree channel_data_tree = Data_Tree("channel");
        channel_data_tree.Nested_Data.push_back(data_tree);
        data_tree = channel_data_tree;
        data_type = data_type + "_channel";

        Types.push_back(data_tree);

        int channel_direction = ch_both;

        getNextToken(); // get channel

        if (CurTok==tok_arrow) {
          channel_direction = ch_sender;
          getNextToken(); // <- ch
        }

        if(CurTok!=tok_identifier)
          LogError(parser_struct->line, "Unexpected token " + ReverseToken(CurTok) + ". Expected argument name.");


        IdName = IdentifierStr;
        getNextToken(); // get arg name;
        
        if (CurTok==tok_arrow) {
          channel_direction = ch_receiver;
          getNextToken(); // ch <-
        }
        ChannelDirections[FnName][IdName] = channel_direction;
      } else
          LogError(parser_struct->line, "Unexpected token " + ReverseToken(CurTok) + ". Expected argument name.");
     

      ArgNames.push_back(IdName);



      if(Classes.count(data_type)>0)
        Object_toClass[FnName][IdName] = Data_Tree(data_type); 


      if (CurTok=='=') {
          getNextToken();
          Inits.push_back(std::move(ParseExpression(parser_struct, parser_struct->class_name)));
      } 
    }
    
    if (CurTok == tok_space)
        getNextToken();

    if (CurTok == ')')
        break;
    
    if (CurTok != ',')
      return LogErrorProto(parser_struct->line, "Expected ')' or ',' at prototype arguments list.");
    getNextToken(); // eat ,

    if (CurTok == tok_space)
        getNextToken();
  }
  getNextToken(); // eat ')'.


  // () <>
  if (CurTok=='<') {// Compiletime values
      getNextToken(); // eat '<'
      while(true) {
          if (CurTok!=tok_data&&CurTok!=tok_struct)
            return LogErrorProto(parser_struct->line, "Prototype compiletime args require a data type.");

          Data_Tree data_tree = ParseDataTree(IdentifierStr, in_vec(IdentifierStr, compound_tokens), parser_struct);

          if (CurTok!=tok_identifier)
            return LogErrorProto(parser_struct->line, "Prototype compiletime args require name");
          std::string arg_name = IdentifierStr;
          getNextToken(); 
          if (CurTok==',')
              getNextToken(); 

          data_typeVars[FnName][arg_name] = data_tree;
          Fn_Compiled_Args[FnName].push_back(std::make_unique<CompiledArgs>(data_tree, arg_name));

          if (CurTok=='>')
              break;
      }  
      getNextToken(); // eat >
  }
    
  // Verify right number of names for operator.
  if (Kind && ArgNames.size() != Kind)
    return LogErrorProto(parser_struct->line, "Prototype got an invalid amount of operators.");

  if (CurTok!=tok_space)
    LogError(parser_struct->line, "Post prototype parsing requires a line break.");
  getNextToken();


  // if (begins_with(FnName, "layout")) {
  //       std::cout << ">>>>>>NORMAL PROTOTYPE  " << FnName << "\n";
  // }
  // if (has_generic)
  //       std::cout << ">>>>>>GENERIC PROTOTYPE  " << FnName << "\n";

  auto proto = std::make_unique<PrototypeAST>(parser_struct, FnName,
                                         return_data_type, _class,
                                         method,
                                         std::move(ArgNames),
                                         std::move(Types), is_op,
                                         BinaryPrecedence);
  proto->SetDefaultArgs(std::move(Inits));

  if (has_generic) {
      FnTemplates[proto->Name].push_back(CallArgsTy(proto->Types));
      proto->is_generic = has_generic;
  }
  return std::move(proto); 
}


std::unique_ptr<ExprAST> ParseImport(Parser_Struct *parser_struct) {
  getNextToken(); // eat import

  if(CurTok!=tok_identifier)
    return LogError(parser_struct->line, "Expected library name after \"import\". Got token: " + std::to_string(CurTok) + " - " + ReverseToken(CurTok) + ".");

  bool is_default = false;
  if(IdentifierStr=="default") {
    // std::cout << "Got a default import" << ".\n";
    is_default=true;
    getNextToken();
  }

  // Get lib name
  std::string lib_name = IdentifierStr;
  int dots=0; 
  while (tokenizer->seen_dot) {
      getNextToken(); // eat dot
      getNextToken();
      lib_name += "/" + IdentifierStr;
  }

  getNextToken(true);
  
  std::string full_path_lib = lib_name+".nv";
  if (tokenizer->dir!="")
      full_path_lib = tokenizer->dir+"/"+full_path_lib;

  // Import logic
  if(fs::exists(full_path_lib)) {
    import_NEVE_File(full_path_lib); // changed current
    return nullptr;
  } else
    return std::make_unique<LibImportExprAST>(lib_name, is_default, parser_struct);
}



/// definition ::= 'def' prototype expression
std::unique_ptr<FunctionAST> ParseDefinition(Parser_Struct *parser_struct, std::string class_name) {
  
  int cur_level_tabs = SeenTabs;

  bool is_constructor = (CurTok==tok_constructor);
  if (CurTok==tok_def||CurTok==tok_gpu||CurTok==tok_kernel)
      getNextToken(); // eat def.


  auto Proto = ParsePrototype(parser_struct, is_constructor);
  if (!Proto) {
      std::cout << "failed to parse prototype " << "\n";
      std::exit(0);
    return nullptr;
  }

  parser_struct->sfn(Proto->getName());
  // parser_struct->fnname = new Fnname(Proto->getName());
  // parser_struct->base_name = Proto->BaseName;
  parser_struct->has_compiled_args = Fn_Compiled_Args.count(parser_struct->fn())>0;
  
  std::vector<std::unique_ptr<ExprAST>> Body;



  bool has_safe_point=false;
  while(!in_char(CurTok, terminal_tokens)) {
    if (SeenTabs <= cur_level_tabs && CurTok != tok_space)
      break;
       
    
    handle_tok_space();

    if (SeenTabs <= cur_level_tabs)
      break;

    auto body = std::move(ParseExpression(parser_struct, class_name));

    bool has_call = body->GetNeedGCSafePoint();
    if(has_call && !has_safe_point) {
        has_safe_point=true;
        Body.push_back(std::make_unique<GCSafePointExprAST>(parser_struct));
    }

    Body.push_back(std::move(body));
  }


  //std::cout << "function number of expressions: " << Body.size() << "\n";

  if (Body.size()==0) {
    std::string _error = "Function " + parser_struct->fn() + "'s body was not declared.";  
    LogError(parser_struct->line, _error);
    return nullptr;
  } 

  return std::make_unique<FunctionAST>(parser_struct, std::move(Proto), std::move(Body));
}


/// toplevelexpr ::= expression
std::unique_ptr<FunctionAST> ParseTopLevelExpr(Parser_Struct *parser_struct) {
  
  
  std::vector<std::unique_ptr<ExprAST>> Body;
  while(!in_char(CurTok, terminal_tokens)) {
    Body.push_back(std::move(ParseExpression(parser_struct)));
    // std::cout << "curtok post " << CurTok << ".\n";

    while(CurTok==tok_space)
      getNextToken();
  }

  // Make an anonymous proto.
  
  auto Proto = std::make_unique<PrototypeAST>(parser_struct, "__anon_expr",
                                                Data_Tree("float"), "", "",
                                                std::vector<std::string>(),
                                                std::vector<Data_Tree>(), 
                                                false, 0);
    
  return std::make_unique<FunctionAST>(parser_struct, std::move(Proto), std::move(Body));
  
  return nullptr;
}



/// external ::= 'extern' prototype
std::unique_ptr<PrototypeAST> ParseExtern(Parser_Struct *parser_struct) {
  getNextToken(); // eat extern.
  return ParsePrototype(parser_struct);
}



std::unique_ptr<ExprAST> ParseClass(Parser_Struct *parser_struct) {
  getNextToken(); // eat class.

  if (CurTok != tok_identifier)
    return LogError(parser_struct->line, "Expected class name");
  std::string Name = IdentifierStr;


  std::vector<uint16_t> class_pointers;
  std::vector<uint16_t> class_pointers_type;
  uint16_t pointers_count = 0;

  uint16_t type16 = data_type_count;
  data_name_to_type()[Name] = data_type_count;
  data_type_to_name()[data_type_count++] = Name;



  getNextToken(); // eat name

  if(CurTok==tok_space)
    getNextToken();
  

  int last_offset=0, last_attr_idx=0;
  while (in_vec(CurTok,
               {tok_data, tok_view, tok_identifier, tok_struct, tok_channel})) {

    std::string data_type = IdentifierStr;
    bool is_object  = Classes.count(data_type)>0;
    bool is_channel = CurTok==tok_channel;

    bool is_owned=false,is_view=false;
    bool is_struct = in_vec(data_type,compound_tokens)||data_type=="channel"; 
    
    Data_Tree data_tree = ParseDataTree(data_type,
                                        is_struct, parser_struct,
                                        is_owned, is_view);

    
    
    
    while(true) {
      if (CurTok!=tok_identifier)
        LogError(parser_struct->line, "Class " + Name + " variables definition requires simple non-attribute names.");
      
      if (is_object)
        Object_toClass[Name][IdentifierStr] = Data_Tree(data_type);


      typeVars[Name][IdentifierStr] = data_type; 
      data_typeVars[Name][IdentifierStr] = data_tree; 
      ClassVariables[Name][IdentifierStr] = last_offset;
      ClassAttrs[Name][IdentifierStr] = last_attr_idx++;
      ClassAttrsName[Name].push_back(IdentifierStr);

      if(is_view) {
          fn_class_views[Name].push_back(IdentifierStr);
      }

      llvm::Type *Ty;


      if (data_type=="float") {
          Ty = floatTy;
      } else if(data_type=="i8"||data_type=="char") {
          Ty = int8Ty;
      } else if(data_type=="int") {
          Ty = intTy;
      } else if(data_type=="i64") {
          Ty = int64Ty;
      } else if(data_type=="i16") {
          Ty = int16Ty;
      } else if(data_type=="bool") {
          Ty = boolTy;
      } else if(data_type=="str") {
          Ty = struct_types["DT_str"];
      } else {
        class_pointers.push_back(last_offset);
        class_pointers_type.push_back(data_name_to_type()[data_type]);
        Ty = int8PtrTy;
        pointers_count++;
      }
      last_offset+=TheModule->getDataLayout().getTypeAllocSize(Ty);

      if(is_channel)
        ChannelDirections[Name][IdentifierStr] = ch_both;
      

      getNextToken(); // eat name

      if (CurTok!=',')
        break;

      getNextToken(); // eat ','
    }
    while (CurTok==tok_space)
      getNextToken();
  }
  Classes[Name] = 1;




  if (CurTok!=tok_constructor)
    return LogErrorNextBlock(parser_struct->line, "Class " + Name + " requires constructor, got token: "  + ReverseToken(CurTok));



  parser_struct->class_name = Name;
  std::vector<std::string> methods;

  std::vector<fn_descriptor> Functions;

  while(CurTok==tok_constructor||CurTok==tok_def) {
    if(SeenTabs==0)
      break;

    auto Func = ParseDefinition(parser_struct->Copy(), Name);
    if (!Func)
      return nullptr;
    
    // std::cout << "THE FUNCTION WAS CREATED AS: " << Func->getProto().getName() << "\n";


    PrototypeAST proto = Func->getProto();
    std::string proto_name = proto.getName();


    if (proto.is_generic) {
        TheJIT->addGeneric(std::move(Func));
        continue;
    } 


    if(!has_main) { // LSP info
      fn_descriptor fn_d = fn_descriptor(remove_substring(proto_name, Name+"_"), proto.ReturnType.Type); 
      for (int i=1; i<proto.Types.size(); ++i) {
        fn_d.ArgTypes.push_back(proto.Types[i-1].toString());
        fn_d.ArgNames.push_back(proto.Args[i]);
      }
      Functions.push_back(fn_d);
    }

    FunctionProtos[proto_name] =
      std::make_unique<PrototypeAST>(proto);

    if(has_main)
      ExitOnErr(TheJIT->addAST(std::move(Func)));

    if(CurTok==';')
      getNextToken();
    

    if (ends_with(proto_name, "disown"))
        FunctionChecks(proto_name);

    handle_tok_space();
    // if(CurTok==tok_space)
    //   getNextToken();

  }
  
  std::unique_ptr<ClassExprAST> class_expr = std::make_unique<ClassExprAST>(parser_struct, Name, Functions);
  
  return std::move(class_expr);
}

#pragma once

#include <iostream>
#include <map>
#include <string>
#include <vector>



struct Data_Tree {
    std::vector<Data_Tree> Nested_Data;
    std::vector<std::string> Tiles;
    std::string Type="";
    bool empty=true, is_array=false, is_buffer=false, retry=false,
         is_generic=false, is_smem=false, is_borrow=false, is_view=false;
    int is_own=0;
    
    Data_Tree() = default;
    Data_Tree(std::string, std::vector<Data_Tree> nested_data);
    Data_Tree(std::string);


    bool CompareMap(Data_Tree&) const;
    bool IsTemplate() const;
    int Compare(Data_Tree, bool accept_equivalent=true) const;
    size_t Hash() const;
    void Print(bool break_line=true) const;
    std::string toString() const;
    bool IsAnyComposite() const;
    bool IsComposite() const;
    bool IsPrimary() const;
    bool IsFromArena() const;
    bool IsTraversable() const;
    void PrintTile() const;
    std::vector<std::string> GetTile() const;
    bool IsInteger() const;
    bool HasSmem() const;
    bool IsBuffered() const;
    bool HasGeneric() const;
    bool IsLayoutUnpack(Data_Tree R) const;
    bool IsFunction() const;
    bool Has(std::string type) const;
    std::vector<Data_Tree> FilterLayoutDims() const;
};




extern std::map<std::string, Data_Tree> fn_ret_dt;


Data_Tree GenericUnmangleType(Data_Tree dt, Data_Tree generic_dt);
std::string UnmangleVec(Data_Tree dt);
std::string UnmangleDT_Call(Data_Tree dt);
void print_dt_vec(std::vector<Data_Tree> dt);

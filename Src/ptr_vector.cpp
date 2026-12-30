
#include "ptr_vector.h"
#include "UnitTest.h"

namespace AriaMaestosa
{
        
    UNIT_TEST( VectorSortTest )
    {
        SortableVector<int> s;
        for (int n=0; n<100; n++) s.push_back(n);
        
        s.insertionSort();
        
        for (int n=0; n<100; n++) require_e(s[n], ==, n, "Vector sorted correctly");
    }
        
    UNIT_TEST( VectorSortTest2 )
    {
        SortableVector<int> s;
        for (int n=0; n<100; n++) s.push_back(99-n);
        
        s.insertionSort();
                
        for (int n=0; n<100; n++) require_e(s[n], ==, n, "Vector sorted correctly");
    }
    
    UNIT_TEST( VectorSortTest3 )
    {
        SortableVector<int> s;
        s.push_back(1);
        s.push_back(99);
        s.push_back(2);
        s.push_back(98);
        s.push_back(3);
        s.push_back(97);
        s.push_back(4);
        s.push_back(96);
        s.push_back(4);
        s.push_back(4);
        s.push_back(96);

        s.insertionSort();
        
        require_e(s[0],  ==, 1,  "Vector sorted correctly");
        require_e(s[1],  ==, 2,  "Vector sorted correctly");
        require_e(s[2],  ==, 3,  "Vector sorted correctly");
        require_e(s[3],  ==, 4,  "Vector sorted correctly");
        require_e(s[4],  ==, 4,  "Vector sorted correctly");
        require_e(s[5],  ==, 4,  "Vector sorted correctly");
        require_e(s[6],  ==, 96, "Vector sorted correctly");
        require_e(s[7],  ==, 96, "Vector sorted correctly");
        require_e(s[8],  ==, 97, "Vector sorted correctly");
        require_e(s[9],  ==, 98, "Vector sorted correctly");
        require_e(s[10], ==, 99, "Vector sorted correctly");
    }
    
    /** Compared by key only */
    struct SortItem
    {
        int m_key, m_id;
        SortItem(int key, int id) : m_key(key), m_id(id) {}
        bool operator<(const SortItem& other) const { return m_key < other.m_key; }
    };
    
    UNIT_TEST( PtrVectorSortIsStable )
    {
        const int keys[]     = { 5, 1, 5, 3, 1, 5 };
        const int expected[] = { 1, 4, 3, 0, 2, 5 };
        
        ptr_vector<SortItem> v;
        for (int n=0; n<6; n++) v.push_back( new SortItem(keys[n], n) );
        v.insertionSort();
        for (int n=0; n<6; n++) require_e(v[n].m_id, ==, expected[n], "sorted, and equal items keep their order");
    }
}

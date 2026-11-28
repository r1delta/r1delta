/*	see copyright notice in squirrel.h */
#ifndef _SQUTILS_H_
#define _SQUTILS_H_

#include "squirrel.h"

template<typename T> class sqvector
{
public:
	sqvector() = delete;
	T& top() const { return _vals[_size - 1]; }
	inline SQUnsignedInteger size() const { return _size; }
	bool empty() const { return (_size <= 0); }

	SQUnsignedInteger capacity() const { return _allocated; }
	inline T& back() const { return _vals[_size - 1]; }
	inline T& operator[](SQUnsignedInteger pos) const { return _vals[pos]; }
	T* _vals;

	SQUnsignedInteger _size;
	SQUnsignedInteger _allocated;
};
static_assert(sizeof(sqvector<void*>) == 0x10);

#endif //_SQUTILS_H_

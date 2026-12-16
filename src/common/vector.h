// vector.h - Vector / Vector2D for TsugiBot.
//
// Drop-in superset of the HL25 SDK's dlls/vector.h (same include guard, same
// data layout: three packed floats, identical to the engine's vec3_t), with
// the extra helpers the ReGameDLL_CS bot code relies on (NormalizeInPlace,
// IsLengthLessThan, compound assignment, ...).
//
// This header MUST be included before <extdll.h>: it claims the VECTOR_H
// guard so the SDK's own, smaller, Vector class is skipped.

#ifndef VECTOR_H
#define VECTOR_H

#include <math.h>

typedef float vec_t;
typedef float real_t;

class Vector2D
{
public:
	Vector2D() : x(0), y(0) {}
	Vector2D(float X, float Y) : x(X), y(Y) {}

	Vector2D operator-() const { return Vector2D(-x, -y); }
	bool operator==(const Vector2D &v) const { return x == v.x && y == v.y; }
	bool operator!=(const Vector2D &v) const { return !(*this == v); }

	Vector2D operator+(const Vector2D &v) const { return Vector2D(x + v.x, y + v.y); }
	Vector2D operator-(const Vector2D &v) const { return Vector2D(x - v.x, y - v.y); }
	Vector2D operator*(float fl) const { return Vector2D(x * fl, y * fl); }
	Vector2D operator/(float fl) const { return Vector2D(x / fl, y / fl); }

	Vector2D &operator+=(const Vector2D &v) { x += v.x; y += v.y; return *this; }
	Vector2D &operator-=(const Vector2D &v) { x -= v.x; y -= v.y; return *this; }
	Vector2D &operator*=(float fl) { x *= fl; y *= fl; return *this; }
	Vector2D &operator/=(float fl) { x /= fl; y /= fl; return *this; }

	void Clear() { x = y = 0; }
	float Length() const { return sqrtf(x * x + y * y); }
	float LengthSquared() const { return x * x + y * y; }
	bool IsLengthLessThan(float length) const { return LengthSquared() < length * length; }
	bool IsLengthGreaterThan(float length) const { return LengthSquared() > length * length; }

	operator float *() { return &x; }
	operator const float *() const { return &x; }

	Vector2D Normalize() const
	{
		float len = Length();
		if (len == 0.0f)
			return Vector2D(0, 0);
		return Vector2D(x / len, y / len);
	}

	float NormalizeInPlace()
	{
		float len = Length();
		if (len > 0.0f) { x /= len; y /= len; }
		else { x = 1.0f; y = 0.0f; }
		return len;
	}

	bool IsZero(float tolerance = 0.01f) const
	{
		return x > -tolerance && x < tolerance && y > -tolerance && y < tolerance;
	}

	vec_t x, y;
};

inline float DotProduct(const Vector2D &a, const Vector2D &b) { return a.x * b.x + a.y * b.y; }
inline Vector2D operator*(float fl, const Vector2D &v) { return v * fl; }

class Vector
{
public:
	Vector() : x(0), y(0), z(0) {}
	Vector(float X, float Y, float Z) : x(X), y(Y), z(Z) {}
	Vector(const float *rgfl) : x(rgfl[0]), y(rgfl[1]), z(rgfl[2]) {}

	Vector operator-() const { return Vector(-x, -y, -z); }
	bool operator==(const Vector &v) const { return x == v.x && y == v.y && z == v.z; }
	bool operator!=(const Vector &v) const { return !(*this == v); }

	Vector operator+(const Vector &v) const { return Vector(x + v.x, y + v.y, z + v.z); }
	Vector operator-(const Vector &v) const { return Vector(x - v.x, y - v.y, z - v.z); }
	Vector operator*(float fl) const { return Vector(x * fl, y * fl, z * fl); }
	Vector operator/(float fl) const { return Vector(x / fl, y / fl, z / fl); }

	Vector &operator+=(const Vector &v) { x += v.x; y += v.y; z += v.z; return *this; }
	Vector &operator-=(const Vector &v) { x -= v.x; y -= v.y; z -= v.z; return *this; }
	Vector &operator*=(float fl) { x *= fl; y *= fl; z *= fl; return *this; }
	Vector &operator/=(float fl) { x /= fl; y /= fl; z /= fl; return *this; }

	void Clear() { x = y = z = 0; }
	void CopyToArray(float *rgfl) const { rgfl[0] = x; rgfl[1] = y; rgfl[2] = z; }

	float Length() const { return sqrtf(x * x + y * y + z * z); }
	float LengthSquared() const { return x * x + y * y + z * z; }
	float Length2D() const { return sqrtf(x * x + y * y); }

	operator float *() { return &x; }
	operator const float *() const { return &x; }

	Vector Normalize() const
	{
		float len = Length();
		if (len == 0.0f)
			return Vector(0, 0, 1);
		return Vector(x / len, y / len, z / len);
	}

	float NormalizeInPlace()
	{
		float len = Length();
		if (len > 0.0f) { x /= len; y /= len; z /= len; }
		else { x = 0; y = 0; z = 1; }
		return len;
	}

	Vector2D Make2D() const { return Vector2D(x, y); }

	bool IsLengthLessThan(float length) const { return LengthSquared() < length * length; }
	bool IsLengthGreaterThan(float length) const { return LengthSquared() > length * length; }

	bool IsZero(float tolerance = 0.01f) const
	{
		return x > -tolerance && x < tolerance &&
			y > -tolerance && y < tolerance &&
			z > -tolerance && z < tolerance;
	}

	vec_t x, y, z;
};

inline Vector operator*(float fl, const Vector &v) { return v * fl; }
inline float DotProduct(const Vector &a, const Vector &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float DotProduct2D(const Vector &a, const Vector &b) { return a.x * b.x + a.y * b.y; }
inline Vector CrossProduct(const Vector &a, const Vector &b)
{
	return Vector(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

#endif // VECTOR_H

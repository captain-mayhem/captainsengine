#ifndef QUATERNION_H
#define QUATERNION_H

#include <cge_export.h>

#include <cmath>

//! A quaternion (x, y, z, w); unit quaternions are rotations
/*! The default constructor gives all zeros, as before; identity() is the
    rotation that turns nothing. Matrix(const Quaternion&) makes the
    rotation matrix. */
class CGE_API Quaternion{
public:
  Quaternion(){x=0.0f;y=0.0f;z=0.0f;w=0.0f;}
  Quaternion(float qx, float qy, float qz, float qw){x=qx;y=qy;z=qz;w=qw;}
  //! the rotation that turns nothing
  static Quaternion identity() {return Quaternion(0, 0, 0, 1);}
  //! the rotation by angle (radians) around an axis of length 1
  static Quaternion fromAxisAngle(float ax, float ay, float az, float angle){
    float s = sinf(angle*0.5f);
    return Quaternion(ax*s, ay*s, az*s, cosf(angle*0.5f));
  }
  //! the product: the rotation by q first, then by this one
  Quaternion operator*(const Quaternion& q) const{
    return Quaternion(w*q.x+x*q.w+y*q.z-z*q.y,
                      w*q.y-x*q.z+y*q.w+z*q.x,
                      w*q.z+x*q.y-y*q.x+z*q.w,
                      w*q.w-x*q.x-y*q.y-z*q.z);
  }
  float dot(const Quaternion& q) const {return x*q.x+y*q.y+z*q.z+w*q.w;}
  float length() const {return sqrtf(dot(*this));}
  //! the quaternion scaled to length 1; the identity for a zero quaternion
  Quaternion normalized() const{
    float len = length();
    if (len <= 0.0f)
      return identity();
    return Quaternion(x/len, y/len, z/len, w/len);
  }
  //! the spherical interpolation from a (t = 0) to b (t = 1), the shorter way round
  /*! The inputs should have length 1, and so has the result. */
  static Quaternion slerp(const Quaternion& a, const Quaternion& b, float t){
    Quaternion end = b;
    float d = a.dot(b);
    //q and -q are the same rotation; the one nearer to a is the shorter way
    if (d < 0.0f){
      d = -d;
      end = Quaternion(-b.x, -b.y, -b.z, -b.w);
    }
    float wa, wb;
    if (d > 0.9995f){
      //nearly the same: a straight line is as good, and sin(angle) would be about 0
      wa = 1.0f-t;
      wb = t;
    }
    else{
      float angle = acosf(d);
      float s = sinf(angle);
      wa = sinf((1.0f-t)*angle)/s;
      wb = sinf(t*angle)/s;
    }
    return Quaternion(wa*a.x+wb*end.x, wa*a.y+wb*end.y, wa*a.z+wb*end.z, wa*a.w+wb*end.w).normalized();
  }
  union{
    struct{
      float x;
      float y;
      float z;
      float w;
    };
    float data[4];
  };
};

#endif


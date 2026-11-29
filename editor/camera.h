#ifndef EDITOR_CAMERA_H
#define EDITOR_CAMERA_H

#include <renderer/camera.h>

class EditCam : public CGE::Camera{
public:
  EditCam();
  //! set translation of the camera
  void setCamTrafo(const CGE::Matrix& mat) { camTrafo_ = mat; updatePosition(); }
  //! set transformation of the camera
  void multCamTrafo(const CGE::Matrix& mat) { camTrafo_ = mat * camTrafo_; updatePosition(); }
  //! get view matrix
  CGE::Matrix getViewMat() const { return camTrafo_; }
  //! the direction the camera looks, its right and up
  const CGE::Vec3f& getForward() const { return mForward; }
  const CGE::Vec3f& getSide() const { return mSide; }
  const CGE::Vec3f& getUp() const { return mUp; }
  //! moves the camera, and the point it orbits with it (offset in the world)
  void pan(const CGE::Vec3f& offset);
  //! turns the camera around the point it orbits (rot: a rotation in view space)
  void orbit(const CGE::Matrix& rot);
  //! moves the camera forward (backward for negative units), towards the point it orbits
  void moveForward(float units);
  //! looks at center from distance, from the direction the camera looks now; it orbits center then
  void lookAtFrom(const CGE::Vec3f& center, float distance);
  //! the distance in front of the camera of the point it orbits
  float getOrbitDistance() const { return mOrbitDistance; }
  void setOrbitDistance(float distance) { mOrbitDistance = distance > 0.01f ? distance : 0.01f; }
private:
  void updatePosition();
  //! the camera transformation
  CGE::Matrix camTrafo_;
  //! the distance in front of the camera of the point it orbits
  float mOrbitDistance;
};

#endif

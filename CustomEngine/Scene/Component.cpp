#include "GameObject.h"

namespace Scene
{
	GameObject& Component::GetGameObject() const
	{
		assert(m_gameObject != nullptr && "the component is not added to a game object yet");
		return *m_gameObject;
	}

	void Component::Destroy()
	{
		assert(this != &GetGameObject().transform && "a transform cannot be destroyed");
		m_destroyRequested = true;
	}
}

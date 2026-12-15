// Type information for classes marked with CLASS(). ReflectionGenerator reads the marks in the headers of a project and writes
// the definitions that GENERATED_BODY() declares; Reflection.props connects it to the build.
#pragma once

#include "..\Math\Quaternion.h"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

// Marks a class for reflection. The class needs GENERATED_BODY() and can have one public parent, which is reflected too, followed
// by public interfaces (Reflection::Interface): class Name : public Parent, public Interface1, public Interface2.
#define CLASS()

// Declares the functions that the generated code defines. Put it first in the class body: it leaves the access private.
#define GENERATED_BODY() \
public: \
	static const ::Reflection::TypeInfo& StaticType(); \
	virtual const ::Reflection::TypeInfo& GetType() const; \
private:

// Marks a member variable of a CLASS() class for reflection. Besides the types of PropertyType, it can be a std::vector of one of
// them but a pointer (PropertyType::Array).
#define PROPERTY()

// Marks a member variable of a CLASS() class as run-time state: reflected like a PROPERTY() and saved with the game
// (Scene/WorldSnapshot.h), but not in level and prefab files. It cannot be an array.
#define STATE()

namespace Reflection
{
	// Level files hold each type as a JSON value of its own shape (Scene/LevelFile.cpp), which fails to build until it takes a
	// new type.
	enum class PropertyType
	{
		Bool,
		Int32,
		UInt32,
		Float,
		Vector2,
		Vector3,
		Vector4,
		Quaternion,
		String,
		Pointer,	// to a CLASS() class
		Array,		// std::vector of one of the types before Pointer
	};

	namespace Internal
	{
		// The elements of a std::vector, void for other types.
		template <typename T>
		struct ArrayOf
		{
			using Element = void;
		};

		template <typename T>
		struct ArrayOf<std::vector<T>>
		{
			using Element = T;
		};

		// Nothing for a type that a property cannot have.
		template <typename T>
		constexpr std::optional<PropertyType> TypeOf()
		{
			if constexpr (std::is_same_v<T, bool>) return PropertyType::Bool;
			else if constexpr (std::is_same_v<T, int32_t>) return PropertyType::Int32;
			else if constexpr (std::is_same_v<T, uint32_t>) return PropertyType::UInt32;
			else if constexpr (std::is_same_v<T, float>) return PropertyType::Float;
			else if constexpr (std::is_same_v<T, Math::Vector2>) return PropertyType::Vector2;
			else if constexpr (std::is_same_v<T, Math::Vector3>) return PropertyType::Vector3;
			else if constexpr (std::is_same_v<T, Math::Vector4>) return PropertyType::Vector4;
			else if constexpr (std::is_same_v<T, Math::Quaternion>) return PropertyType::Quaternion;
			else if constexpr (std::is_same_v<T, std::string>) return PropertyType::String;
			else if constexpr (std::is_pointer_v<T> && requires { std::remove_pointer_t<T>::StaticType(); }) return PropertyType::Pointer;
			else if constexpr (!std::is_void_v<typename ArrayOf<T>::Element>)
			{
				constexpr std::optional<PropertyType> element = TypeOf<typename ArrayOf<T>::Element>();
				if (element && *element != PropertyType::Pointer && *element != PropertyType::Array)
				{
					return PropertyType::Array;
				}
				return std::nullopt;
			}
			else return std::nullopt;
		}
	}

	// A constraint, so that the compiler reports a wrong type where the generated code or a caller uses it.
	template <typename T>
	concept PropertyValue = Internal::TypeOf<T>().has_value();

	// A CLASS() class or a class derived from one.
	template <typename T>
	concept Reflected = requires { T::StaticType(); };

	// A base of a CLASS() class after its parent: virtual functions and no data members (its size is the virtual table pointer),
	// and a destructor that is not public, because the object is not deleted through it. Code that wants the interface of an
	// object finds it with dynamic_cast. The generated code checks this and that it is not Reflected.
	template <typename T>
	concept Interface = std::is_polymorphic_v<T> && sizeof(T) == sizeof(void*) && !std::is_destructible_v<T>;

	struct TypeInfo;

	struct PropertyInfo
	{
		std::string_view name;
		PropertyType type;
		PropertyType element;	// Of the elements of an Array property; the same as type for the other types.
		// The class that a Pointer property points to, nullptr for other types. A function, because a class can point to itself.
		const TypeInfo& (*pointeeType)();
		// Takes a pointer to the class that declares the property and returns the address of the property in it.
		void* (*address)(void* object);
		// For a Pointer property: the complete object it points to (dynamic_cast<void*>), or nullptr. nullptr for other types.
		// Through these the pointer is read and written as its declared type, which a cast of the address to void** would not do.
		void* (*readPointer)(void* object);
		// For a Pointer property: sets it to `pointee`, the pointeeType() part of an object (see Upcast), or nullptr. nullptr for
		// other types.
		void (*writePointer)(void* object, void* pointee);

		// The property in `object`, a pointer to the class that declares it (see PartOf). T has to be the declared type.
		template <PropertyValue T>
		T& Value(void* object) const
		{
			assert(type == *Internal::TypeOf<T>() && "T is not the type of the property");
			if constexpr (std::is_pointer_v<T>)
			{
				assert(&pointeeType() == &std::remove_pointer_t<T>::StaticType() && "T points to another class than the property");
			}
			else if constexpr (*Internal::TypeOf<T>() == PropertyType::Array)
			{
				assert(element == *Internal::TypeOf<typename Internal::ArrayOf<T>::Element>() && "T holds other elements than the property");
			}
			return *static_cast<T*>(address(object));
		}
	};

	struct TypeInfo
	{
		std::string_view name;	// with the enclosing namespaces, like "Game::Player"
		size_t size;
		const TypeInfo* parent;	// nullptr for a class without a parent
		// Takes a pointer to this type and returns a pointer to its parent part. nullptr for a class without a parent.
		void* (*toParent)(void* object);
		std::span<const PropertyInfo> properties;	// declared in this class, in order. Those of the parent are in parent->properties
		std::span<const PropertyInfo> states;		// marked with STATE(), like the properties
		// Returns a new object, or is nullptr for a class without a public default constructor. Create<T> takes ownership of it.
		void* (*create)();

		bool IsA(const TypeInfo& type) const
		{
			for (const TypeInfo* ancestor = this; ancestor != nullptr; ancestor = ancestor->parent)
			{
				if (ancestor == &type)
				{
					return true;
				}
			}
			return false;
		}

		// A new object of this type, owned through T, which has to be this type or one of its parents.
		template <typename T>
		std::unique_ptr<T> Create() const;
	};

	// Converts a pointer to an object of type `from` into a pointer to its `to` part. `to` has to be `from` or one of its parents.
	inline void* Upcast(void* object, const TypeInfo& from, const TypeInfo& to)
	{
		for (const TypeInfo* type = &from; type != &to; type = type->parent)
		{
			assert(type->parent != nullptr && "the type is not a parent of the object");
			object = type->toParent(object);
		}
		return object;
	}

	// The `type` part of a reflected object, for PropertyInfo::Value. `type` has to be the type of the object or one of its parents.
	template <typename T>
	void* PartOf(T& object, const TypeInfo& type)
	{
		return Upcast(dynamic_cast<void*>(&object), object.GetType(), type);
	}

	template <typename T>
	std::unique_ptr<T> TypeInfo::Create() const
	{
		static_assert(std::has_virtual_destructor_v<T>, "the object is deleted through T");
		assert(create != nullptr && "the type has no public default constructor");
		assert(IsA(T::StaticType()) && "T is not the type or one of its parents");
		return std::unique_ptr<T>(static_cast<T*>(Upcast(create(), *this, T::StaticType())));
	}

	namespace Internal
	{
		inline std::unordered_map<std::string_view, const TypeInfo*>& Types()
		{
			static std::unordered_map<std::string_view, const TypeInfo*> types;
			return types;
		}

		template <typename>
		struct Member;

		template <typename TClass, typename TValue>
		struct Member<TValue TClass::*>
		{
			using Class = TClass;
			using Value = TValue;
		};

		template <auto member>
		void* Address(void* object)
		{
			return &(static_cast<typename Member<decltype(member)>::Class*>(object)->*member);
		}
	}

	// The registered type with this name, which includes the namespaces. nullptr if there is none.
	inline const TypeInfo* FindType(std::string_view name)
	{
		const auto found = Internal::Types().find(name);
		return found == Internal::Types().end() ? nullptr : found->second;
	}

	// The generated code of each header registers its types with one of these during static initialization.
	// shortcut: a static library keeps an object file only if something references it, so the types of a generated file that
	// nothing else uses would not register; link with /WHOLEARCHIVE:<library> when a static library first holds CLASS() classes.
	struct Registrar
	{
		Registrar(std::initializer_list<const TypeInfo*> types)
		{
			for (const TypeInfo* type : types)
			{
				Internal::Types().emplace(type->name, type);
			}
		}
	};

	// Used by the generated code inside StaticType, a member function, so that it can name private members.
	template <auto member>
		requires PropertyValue<typename Internal::Member<decltype(member)>::Value>
	PropertyInfo MakeProperty(std::string_view name)
	{
		using Class = typename Internal::Member<decltype(member)>::Class;
		using Value = typename Internal::Member<decltype(member)>::Value;
		constexpr PropertyType type = *Internal::TypeOf<Value>();
		PropertyType element = type;
		if constexpr (type == PropertyType::Array)
		{
			element = *Internal::TypeOf<typename Internal::ArrayOf<Value>::Element>();
		}
		PropertyInfo property = { name, type, element, nullptr, &Internal::Address<member>, nullptr, nullptr };
		if constexpr (std::is_pointer_v<Value>)
		{
			using Pointee = std::remove_pointer_t<Value>;
			property.pointeeType = &Pointee::StaticType;
			property.readPointer = [](void* object) -> void*
			{
				Pointee* const pointee = static_cast<Class*>(object)->*member;
				return pointee == nullptr ? nullptr : dynamic_cast<void*>(pointee);
			};
			property.writePointer = [](void* object, void* pointee)
			{
				static_cast<Class*>(object)->*member = static_cast<Pointee*>(pointee);
			};
		}
		return property;
	}

	// Used by the generated code, which leaves out the states of a class without STATE(). TParent is void for a class without a
	// parent.
	template <typename T, typename TParent>
	TypeInfo MakeType(std::string_view name, std::span<const PropertyInfo> properties, std::span<const PropertyInfo> states = {})
	{
		TypeInfo type = { name, sizeof(T), nullptr, nullptr, properties, states, nullptr };
		if constexpr (!std::is_void_v<TParent>)
		{
			type.parent = &TParent::StaticType();
			type.toParent = [](void* object) -> void* { return static_cast<TParent*>(static_cast<T*>(object)); };
		}
		if constexpr (std::is_default_constructible_v<T>)
		{
			type.create = []() -> void* { return new T(); };
		}
		return type;
	}
}

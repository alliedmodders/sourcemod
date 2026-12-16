#include "../sp_inc.hpp"
#include "../capsule.hpp"
#include "../sdk_types.hpp"

#include <cstdlib>
#include <cstring>
#include <vector>
#include <optional>

// Reference: https://learn.microsoft.com/en-us/cpp/cpp/argument-passing-and-naming-conventions
// Microsoft x86: cdecl is caller-cleaned; stdcall, thiscall and fastcall are
// callee-cleaned. Scalar floating-point results are returned in ST(0).

// windows.h defines VOID, get rid of it
#undef VOID

namespace dhooks::abi {

using namespace KHook::Asm;

enum class TypeClass {
	VOID,
	INTEGER,
	FLOAT,
	MEMORY
};

std::optional<TypeClass> Classify_ReturnType(const ReturnVariable& info) {
	switch (info.dhook_type) {
	case sp::ReturnType_Int:
	case sp::ReturnType_Bool:
	case sp::ReturnType_StringPtr:
	case sp::ReturnType_CharPtr:
	case sp::ReturnType_VectorPtr:
	case sp::ReturnType_CBaseEntity:
	case sp::ReturnType_Edict:
		return TypeClass::INTEGER;
	case sp::ReturnType_Float:
		return TypeClass::FLOAT;
	case sp::ReturnType_String:
	case sp::ReturnType_Vector:
		// string_t has protected data and Vector has user-provided constructors.
		// Neither is a C++03 POD, so MSVC returns both through a hidden pointer.
		return TypeClass::MEMORY;
	case sp::ReturnType_Void:
		return TypeClass::VOID;
	default:
		return {};
	}
}

std::optional<TypeClass> Classify_ParamType(sp::HookParamType type) {
	switch (type) {
	case sp::HookParamType_Int:
	case sp::HookParamType_Bool:
	case sp::HookParamType_StringPtr:
	case sp::HookParamType_CharPtr:
	case sp::HookParamType_VectorPtr:
	case sp::HookParamType_CBaseEntity:
	case sp::HookParamType_ObjectPtr:
	case sp::HookParamType_Edict:
		return TypeClass::INTEGER;
	case sp::HookParamType_Float:
		return TypeClass::FLOAT;
	case sp::HookParamType_String:
	case sp::HookParamType_Object:
		return TypeClass::MEMORY;
	default:
		return {};
	}
}

bool Proccess(sp::CallingConvention conv, std::vector<Variable>& params, ReturnVariable& ret, size_t& stack_size) {
	if (conv != sp::CallConv_CDECL && conv != sp::CallConv_THISCALL &&
		conv != sp::CallConv_STDCALL && conv != sp::CallConv_FASTCALL) {
		globals::sourcemod->LogError(globals::myself, "Invalid Microsoft i386 calling convention!");
		return false;
	}

	ret.reg_index.reset();
	ret.float_reg_index.reset();
	ret.reg_offset = 0;
	if (ret.dhook_custom_register != sp::DHookRegister_Default) {
		globals::sourcemod->LogError(globals::myself, "Custom register for return isn't supported!");
		return false;
	}
	const auto return_class = Classify_ReturnType(ret);
	if (!return_class.has_value()) {
		globals::sourcemod->LogError(globals::myself, "Couldn't classify return type!");
		return false;
	}

	// Skip the return address. Only arguments actually on the stack contribute
	// to stack_size, including a stack-passed hidden return pointer.
	size_t stack_offset = sizeof(void*);
	size_t fastcall_registers_used = 0;
	if (return_class.value() == TypeClass::MEMORY) {
		if (conv == sp::CallConv_FASTCALL) {
			// The supported non-POD C++ returns consume the first fastcall slot.
			ret.reg_index = ECX;
			fastcall_registers_used = 1;
		} else {
			ret.reg_index = ESP;
			ret.reg_offset = stack_offset;
			stack_offset += sizeof(void*);
		}
	}

	for (size_t i = 0; i < params.size(); i++) {
		if (conv != sp::CallConv_CDECL && params[i].dhook_custom_register != sp::DHookRegister_Default) {
			globals::sourcemod->LogError(globals::myself, "Custom argument registers are only supported for cdecl!");
			return false;
		}
	}

	if (conv == sp::CallConv_THISCALL) {
		Variable this_ptr{};
		this_ptr.dhook_type = sp::HookParamType_Int;
		this_ptr.dhook_size = sizeof(void*);
		this_ptr.dhook_pass_flags = sp::DHookPass_ByVal;
		this_ptr.dhook_custom_register = sp::DHookRegister_Default;
		params.insert(params.begin(), this_ptr);
	}

	for (size_t i = 0; i < params.size(); i++) {
		auto& param = params[i];
		param.reg_index.reset();
		param.float_reg_index.reset();
		param.reg_offset.reset();

		if (conv == sp::CallConv_THISCALL && i == 0) {
			param.reg_index = ECX;
			continue;
		}
		if (param.dhook_custom_register != sp::DHookRegister_Default) {
			param.reg_index = Translate_DHookRegister(param.dhook_custom_register);
			auto float_reg = Translate_DHookRegister_Float(param.dhook_custom_register);
			if (float_reg) {
				param.float_reg_index = (AsmFloatRegCode)float_reg.value();
			}
			if ((!param.reg_index && !param.float_reg_index) || (param.reg_index && param.float_reg_index)) {
				globals::sourcemod->LogError(globals::myself, "Invalid register was provided for parameter (%d)!", (int)i);
				return false;
			}
			continue;
		}

		auto cls = Classify_ParamType(param.dhook_type);
		auto size = sp::GetParamTypeSize(param.dhook_type).value_or(param.dhook_size);
		if (param.dhook_pass_flags & sp::DHookPass_ByRef) {
			cls = TypeClass::INTEGER;
			size = sizeof(void*);
		}
		if (!cls.has_value() || size == 0) {
			globals::sourcemod->LogError(globals::myself, "Couldn't classify or size parameter (%d)!", (int)i);
			return false;
		}

		if (conv == sp::CallConv_FASTCALL && cls.value() == TypeClass::INTEGER &&
			size <= sizeof(void*) && fastcall_registers_used < 2) {
			param.reg_index = fastcall_registers_used++ == 0 ? ECX : EDX;
		} else {
			// Microsoft fastcall skips floats and aggregates without consuming
			// ECX/EDX slots. Even a one-word structure is passed on the stack.
			param.reg_index = ESP;
			param.reg_offset = stack_offset;
			stack_offset += (size + 3) & ~size_t(3);
		}
	}

	stack_size = stack_offset - sizeof(void*);
	if (conv != sp::CallConv_CDECL && stack_size > UINT16_MAX) {
		globals::sourcemod->LogError(globals::myself, "stack size is too big, dhooks can't support it!");
		return false;
	}
	return true;
}

void JIT_CallMemberFunction(AsmJit& jit, bool save_general_register[MAX_GENERAL_REGISTERS], bool save_float_register[MAX_FLOAT_REGISTERS], void* this_ptr, const void* mfp, bool post) {
	jit.push(ebp);
	constexpr size_t stack_size = MAX_GENERAL_REGISTERS * sizeof(GeneralRegister) + MAX_FLOAT_REGISTERS * sizeof(FloatRegister);
	jit.sub(esp, stack_size);

	// EAX is saved before it is used to recover ESP or the incoming EBP.
	jit.mov(esp(), eax);
	for (size_t i = 1; i < MAX_GENERAL_REGISTERS; i++) {
		auto reg = AsmReg((AsmRegCode)i);
		if (!save_general_register[i]) {
			continue;
		}
		if (reg == STACK_REG) {
			jit.lea(eax, esp(stack_size + sizeof(void*)));
			jit.mov(esp(i * sizeof(GeneralRegister)), eax);
		} else if (reg == ebp) {
			jit.mov(eax, esp(stack_size));
			jit.mov(esp(i * sizeof(GeneralRegister)), eax);
		} else {
			jit.mov(esp(i * sizeof(GeneralRegister)), reg);
		}
	}
	for (size_t i = 0; i < MAX_FLOAT_REGISTERS; i++) {
		auto reg = AsmFloatReg((AsmFloatRegCode)i);
		if (!save_float_register[i]) {
			continue;
		}
		jit.movsd(esp((MAX_GENERAL_REGISTERS * sizeof(GeneralRegister)) + i * sizeof(FloatRegister)), reg);
	}

	// Windows x86 guarantees word alignment, not System V's entry alignment.
	// EBP keeps the snapshot base while the outgoing stack is aligned down.
	jit.mov(ebp, esp);
	jit.l_and(esp, -16);
	jit.sub(esp, 16);
	jit.mov(esp(), ebp); // saved_register
	jit.mov(esp(sizeof(void*)), post);
	jit.mov(ecx, reinterpret_cast<std::uintptr_t>(this_ptr));
	jit.mov(eax, reinterpret_cast<std::uintptr_t>(mfp));
	jit.call(eax);

	jit.mov(esp, ebp);
	jit.add(esp, stack_size);
	jit.pop(ebp);
}

void JIT_MakeReturn(sp::CallingConvention conv, size_t stack_size, AsmJit& jit, ReturnVariable& ret) {
	const auto cls = Classify_ReturnType(ret).value();
	jit.push(ebp);
	jit.mov(ebp, esp);
	jit.l_and(esp, -16);
	constexpr size_t local_data_size = 32;
	jit.sub(esp, local_data_size);

	if (cls == TypeClass::MEMORY) {
		if (conv == sp::CallConv_FASTCALL) {
			jit.mov(esp(16), ecx);
		} else {
			// thiscall keeps 'this' in ECX; the return pointer is still on the stack.
			jit.mov(eax, ebp(sizeof(void*) * 2));
			jit.mov(esp(16), eax);
		}
	}
	jit.mov(esp(), true);
	jit.mov(eax, reinterpret_cast<std::uintptr_t>(KHook::GetCurrentValuePtr));
	jit.call(eax);

	switch (cls) {
	case TypeClass::VOID:
		break;
	case TypeClass::INTEGER:
		jit.mov(eax, eax());
		jit.mov(esp(16), eax);
		break;
	case TypeClass::FLOAT:
		// Keep the bits in memory until all C++ helper calls have finished.
		jit.mov(eax, eax());
		jit.mov(esp(16), eax);
		break;
	case TypeClass::MEMORY:
		// Presently we only support vector and string_t, custom object will have to wait
		if (ret.dhook_type != sp::ReturnType_String && ret.dhook_type != sp::ReturnType_Vector) {
			std::abort();
		}
		jit.mov(ecx, esp(16));
		if (ret.dhook_type == sp::ReturnType_Vector) {
			for (size_t i = 0; i < sizeof(sdk::Vector); i += sizeof(int)) {
				jit.mov(edx, eax(i));
				jit.mov(ecx(i), edx);
			}
		} else if (ret.dhook_type == sp::ReturnType_String) {
			for (size_t i = 0; i < sizeof(sdk::string_t); i += sizeof(int)) {
				jit.mov(edx, eax(i));
				jit.mov(ecx(i), edx);
			}
		}
		break;
	}

	jit.mov(eax, reinterpret_cast<std::uintptr_t>(KHook::DestroyReturnValue));
	jit.call(eax);
	if (cls == TypeClass::FLOAT) {
		jit.fld(esp(16), x87Size::Float32);
	} else if (cls != TypeClass::VOID) {
		jit.mov(eax, esp(16)); // Memory returns also return their buffer in EAX.
	}

	jit.mov(ecx, ebp(sizeof(void*)));
	jit.mov(esp, ebp);
	jit.pop(ebp);
	if (stack_size != 0 && conv != sp::CallConv_CDECL) {
		jit.add(esp, stack_size);
	}
	// Relocate the return address past any callee-cleaned arguments.
	jit.mov(esp(), ecx);
	jit.retn();
}

void JIT_CallOriginal(sp::CallingConvention conv, AsmJit& jit, ReturnVariable& ret, std::uintptr_t* original_function, size_t stack_size, std::uintptr_t* jit_start) {
	const auto cls = Classify_ReturnType(ret).value();
	// Only ECX is used as scratch before entering the target. In particular,
	// preserve EAX, EDX and the incoming EBP for custom register arguments.
	jit.push(ecx);
	jit.sub(esp, stack_size);
	for (size_t i = 0; i < stack_size; i += sizeof(void*)) {
		jit.mov(ecx, esp(stack_size + sizeof(void*) + sizeof(void*) + i));
		jit.mov(esp(i), ecx);
	}

	jit.mov(ecx, reinterpret_cast<std::uintptr_t>(jit_start));
	jit.mov(ecx, ecx());
	jit.add(ecx, INT32_MAX);
	auto add = jit.get_outputpos();
	jit.push(ecx);
	jit.mov(ecx, reinterpret_cast<std::uintptr_t>(original_function));
	jit.mov(ecx, ecx());
	jit.push(ecx);
	jit.mov(ecx, esp(stack_size + sizeof(void*) * 2));
	jit.retn();
	jit.rewrite<std::int32_t>(add - sizeof(std::int32_t), jit.get_outputpos());

	// Clean stack if it belongs to us
	if (conv == sp::CallConv_CDECL && stack_size != 0) {
		jit.add(esp, stack_size);
	}

	jit.push(ebp);
	jit.mov(ebp, esp);
	jit.l_and(esp, -16);

	// Make some space for local save data, and make it 16 bytes for simplicity
	size_t local_data_size = (ret.dhook_size + 15) & ~15;
	// Six 4-byte arguments plus this padding keep ESP aligned before the call.
	jit.sub(esp, local_data_size + 8);

	std::uintptr_t init_op = 0;
	std::uintptr_t deinit_op = 0;
	switch (cls) {
	case TypeClass::VOID:
		break;
	case TypeClass::INTEGER:
		jit.mov(esp(), eax);

		init_op = reinterpret_cast<std::uintptr_t>(KHook::init_operator<std::uintptr_t>);
		deinit_op = reinterpret_cast<std::uintptr_t>(KHook::deinit_operator<std::uintptr_t>);
		break;
	case TypeClass::FLOAT:
		jit.fstp(esp(), x87Size::Float32);

		init_op = reinterpret_cast<std::uintptr_t>(KHook::init_operator<float>);
		deinit_op = reinterpret_cast<std::uintptr_t>(KHook::deinit_operator<float>);
		break;
	case TypeClass::MEMORY:
		// The original returns its caller-owned buffer in EAX under every conv.
		jit.mov(esp(), eax);

		if (ret.dhook_type == sp::ReturnType_String) {
			init_op = reinterpret_cast<std::uintptr_t>(KHook::init_operator<sdk::string_t>);
			deinit_op = reinterpret_cast<std::uintptr_t>(KHook::deinit_operator<sdk::string_t>);
		} else if (ret.dhook_type == sp::ReturnType_Vector) {
			init_op = reinterpret_cast<std::uintptr_t>(KHook::init_operator<sdk::Vector>);
			deinit_op = reinterpret_cast<std::uintptr_t>(KHook::deinit_operator<sdk::Vector>);
		} else {
			std::abort();
		}
		break;
	}

	// KHook::SaveReturnValue(KHook::Action action, void* ptr_to_return, std::size_t return_size, void* init_op, void* delete_op, bool original)
	jit.push(true); // original

	if (cls == TypeClass::VOID) {
		jit.push(0x0); // deinit_op
		jit.push(0x0); // init_op
		jit.push(0x0); // return_size
		jit.push(0x0); // ptr_to_return
	} else {
		jit.push(deinit_op);      			 // deinit_op
		jit.push(init_op);        			 // init_op
		jit.push((ret.dhook_size + 3) & ~3); // return_size
		if (cls == TypeClass::MEMORY) {
			jit.push(esp(sizeof(void*) * 4));
		} else {
			jit.lea(eax, esp(sizeof(void*) * 4));
			jit.push(eax);        // ptr_to_return
		}
	}

	jit.push((std::uint8_t)KHook::Action::Ignore); // action

	jit.mov(eax, reinterpret_cast<std::uintptr_t>(KHook::SaveReturnValue));
	jit.call(eax);

	jit.mov(esp, ebp);
	jit.pop(ebp);
	jit.add(esp, sizeof(void*));
	jit.retn();
}

void JIT_Recall(sp::CallingConvention, AsmJit& jit, bool save_general_register[MAX_GENERAL_REGISTERS], bool save_float_register[MAX_FLOAT_REGISTERS], size_t stack_size, std::uintptr_t* jit_start) {
	jit.push(ebp);
	jit.mov(ebp, esp);
	jit.push(ebx);
	jit.push(esi);
	jit.push(edi);

	// The recall helper itself is cdecl, even when the target is thiscall/fastcall.
	jit.mov(esi, ebp(sizeof(void*) * 3)); // saved_register
	jit.l_and(esp, -16);
	const size_t local_stack_size = ((stack_size + 15) & ~size_t(15)) + 16;
	jit.sub(esp, local_stack_size);
	jit.mov(esp(local_stack_size - sizeof(void*)), ebp);

	if (stack_size != 0) {
		if (save_general_register[STACK_REG] == false) {
			std::abort();
		}
		jit.mov(eax, esi(sizeof(GeneralRegister) * STACK_REG));
		jit.add(eax, sizeof(void*));
		jit.mov(edi, esp);
		jit.sub(esp, 4);
		jit.push(stack_size);
		jit.push(eax);
		jit.push(edi);
		jit.mov(eax, reinterpret_cast<std::uintptr_t>(memcpy));
		jit.call(eax);
		jit.add(esp, 16);
	}

	jit.mov(eax, reinterpret_cast<std::uintptr_t>(jit_start));
	jit.mov(eax, eax());
	jit.add(eax, INT32_MAX);
	auto add = jit.get_outputpos();
	jit.push(eax);
	jit.push(ebp(sizeof(void*) * 2)); // recall_func

	for (size_t i = 0; i < MAX_FLOAT_REGISTERS; i++) {
		auto reg = AsmFloatReg((AsmFloatRegCode)i);
		if (!save_float_register[i]) {
			continue;
		}
		jit.movsd(reg, esi((MAX_GENERAL_REGISTERS * sizeof(GeneralRegister)) + i * sizeof(FloatRegister)));
	}
	for (size_t i = 0; i < MAX_GENERAL_REGISTERS; i++) {
		auto reg = AsmReg((AsmRegCode)i);
		if (save_general_register[i] && reg != STACK_REG && reg != esi) {
			jit.mov(reg, esi(i * sizeof(GeneralRegister)));
		}
	}
	if (save_general_register[ESI]) {
		jit.mov(esi, esi(ESI * sizeof(GeneralRegister)));
	}
	jit.retn();
	jit.rewrite<std::int32_t>(add - sizeof(std::int32_t), jit.get_outputpos());

	// KHook's recall path skips final return generation, so no convention pops
	// are needed here. The saved frame also survives custom EBP arguments.
	jit.mov(ebp, esp(local_stack_size - sizeof(void*)));
	jit.lea(esp, ebp(-12));
	jit.pop(edi);
	jit.pop(esi);
	jit.pop(ebx);
	jit.pop(ebp);
	jit.retn();
}

}

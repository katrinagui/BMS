/**
  ******************************************************************************
  * @file    network.h
  * @date    2026-05-27T20:48:12+0800
  * @brief   ST.AI Tool Automatic Code Generator for Embedded NN computing
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  ******************************************************************************
  */
#ifndef STAI_NETWORK_DETAILS_H
#define STAI_NETWORK_DETAILS_H

#include "stai.h"
#include "layers.h"

const stai_network_details g_network_details = {
  .tensors = (const stai_tensor[14]) {
   { .size_bytes = 600, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 50, 3}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "input_output" },
   { .size_bytes = 6400, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {4, (const int32_t[4]){1, 50, 1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_gru_GRU_output_0_output0" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_gru_GRU_output_0_output1" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_Gather_output_0_output" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_attention_attn_Gemm_output_0_output" },
   { .size_bytes = 200, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 50, 1}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_attention_MatMul_output_0_output" },
   { .size_bytes = 200, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 50}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_attention_Softmax_output_0_output" },
   { .size_bytes = 6400, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 50, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_attention_Mul_output_0_output" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {3, (const int32_t[3]){1, 1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_attention_ReduceSum_output_0_output" },
   { .size_bytes = 4, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 1}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_fc_grnn_out_Gemm_output_0_output" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_resnet_block_fc1_Gemm_output_0_output" },
   { .size_bytes = 128, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 32}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_resnet_block_relu_Relu_output_0_output" },
   { .size_bytes = 4, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 1}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "_resnet_block_fc2_Gemm_output_0_output" },
   { .size_bytes = 4, .flags = (STAI_FLAG_HAS_BATCH|STAI_FLAG_CHANNEL_LAST), .format = STAI_FORMAT_FLOAT32, .shape = {2, (const int32_t[2]){1, 1}}, .scale = {0, NULL}, .zeropoint = {0, NULL}, .name = "output_output" }
  },
  .nodes = (const stai_node_details[12]){
    {.id = 11, .type = AI_LAYER_GRU_TYPE, .input_tensors = {1, (const int32_t[1]){0}}, .output_tensors = {2, (const int32_t[2]){1, 2}} }, /* _gru_GRU_output_0 */
    {.id = 15, .type = AI_LAYER_GATHER_TYPE, .input_tensors = {1, (const int32_t[1]){2}}, .output_tensors = {1, (const int32_t[1]){3}} }, /* _Gather_output_0 */
    {.id = 16, .type = AI_LAYER_DENSE_TYPE, .input_tensors = {1, (const int32_t[1]){3}}, .output_tensors = {1, (const int32_t[1]){4}} }, /* _attention_attn_Gemm_output_0 */
    {.id = 18, .type = AI_LAYER_MATMUL_TYPE, .input_tensors = {2, (const int32_t[2]){1, 4}}, .output_tensors = {1, (const int32_t[1]){5}} }, /* _attention_MatMul_output_0 */
    {.id = 20, .type = AI_LAYER_SM_TYPE, .input_tensors = {1, (const int32_t[1]){5}}, .output_tensors = {1, (const int32_t[1]){6}} }, /* _attention_Softmax_output_0 */
    {.id = 22, .type = AI_LAYER_ELTWISE_TYPE, .input_tensors = {2, (const int32_t[2]){1, 6}}, .output_tensors = {1, (const int32_t[1]){7}} }, /* _attention_Mul_output_0 */
    {.id = 23, .type = AI_LAYER_REDUCE_TYPE, .input_tensors = {1, (const int32_t[1]){7}}, .output_tensors = {1, (const int32_t[1]){8}} }, /* _attention_ReduceSum_output_0 */
    {.id = 24, .type = AI_LAYER_DENSE_TYPE, .input_tensors = {1, (const int32_t[1]){8}}, .output_tensors = {1, (const int32_t[1]){9}} }, /* _fc_grnn_out_Gemm_output_0 */
    {.id = 25, .type = AI_LAYER_DENSE_TYPE, .input_tensors = {1, (const int32_t[1]){8}}, .output_tensors = {1, (const int32_t[1]){10}} }, /* _resnet_block_fc1_Gemm_output_0 */
    {.id = 26, .type = AI_LAYER_NL_TYPE, .input_tensors = {1, (const int32_t[1]){10}}, .output_tensors = {1, (const int32_t[1]){11}} }, /* _resnet_block_relu_Relu_output_0 */
    {.id = 27, .type = AI_LAYER_DENSE_TYPE, .input_tensors = {1, (const int32_t[1]){11}}, .output_tensors = {1, (const int32_t[1]){12}} }, /* _resnet_block_fc2_Gemm_output_0 */
    {.id = 28, .type = AI_LAYER_ELTWISE_TYPE, .input_tensors = {2, (const int32_t[2]){9, 12}}, .output_tensors = {1, (const int32_t[1]){13}} } /* output */
  },
  .n_nodes = 12
};
#endif

